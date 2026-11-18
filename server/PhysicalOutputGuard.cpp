// SPDX-FileCopyrightText: 2026 KDE Contributors
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include "PhysicalOutputGuard.h"
#include "OutputRestoreJournal.h"
#include "StallPhase.h"

#include <algorithm>

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QProcess>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <unistd.h>

using namespace KRdp::OutputSnapshot;
using namespace Qt::StringLiterals;
using KRdp::StallPhase;

namespace
{
constexpr int KscreenTimeoutMs = 5000;
constexpr int RestoreRetryMs = 2000;
// The settle wait before a replace and after a restore's enable command;
// see waitForPhysical(). Panels that have been in standby make KWin remove
// and re-add the physical outputs when the virtual output is created and
// when they are enabled: DP-1 gone at +0.25 s, HDMI-A-1 at +1.1 s, both back
// by +3.5 s, nothing moves afterwards (hw standby batch v6c, run 4 table).
// The budget bounds the time to the first good read-back with ~2.5 s of
// margin; the stability window catches a read-back that lands before the
// removal starts (a match at +0.1 s is not the end of it).
constexpr int SettlePollMs = 500;
constexpr int SettleTimeoutMs = 6000;
constexpr int SettleStableMs = 1000;
// After the disable: how long an output that vanished under it (a churn
// that started late) is given to come back before the replace is failed.
// The re-add lands at +3.15 s / +3.45 s after the removal (same table), so
// 3 s would miss it by the poll grid when the churn starts at the disable.
constexpr int ReplaceSettleMs = 4000;
/** Between parking the physical outputs and disabling them (replaceParkArgs()). */
constexpr int ParkSettleMs = 100;
const QString KscreenDoctor = u"kscreen-doctor"_s;
// Steve's layout, for the messages that have no snapshot to derive it from.
const QString FallbackRecovery =
    u"kscreen-doctor output.DP-1.enable output.HDMI-A-1.enable output.DP-1.position.0,0 output.HDMI-A-1.position.2560,0 output.DP-1.priority.1 output.HDMI-A-1.priority.2"_s;
const QString GuardOwner = QString::fromLatin1(KRdp::OutputRestoreJournal::OutputGuardOwner);

/** The snapshot as an unconditional journal entry: put back exactly this. */
KRdp::OutputRestoreJournal::Entry toEntry(const QVector<Output> &physical, qint64 pid)
{
    KRdp::OutputRestoreJournal::Entry entry{GuardOwner, pid, {}, {}};
    for (const auto &output : physical) {
        KRdp::OutputRestoreJournal::Fields original;
        original.enabled = output.enabled;
        if (output.enabled) {
            original.position = output.position;
            original.priority = output.priority;
        }
        entry.outputs.append({output.name, original, {}});
    }
    return entry;
}

QVector<Output> fromEntry(const KRdp::OutputRestoreJournal::Entry &entry)
{
    QVector<Output> physical;
    for (const auto &output : entry.outputs) {
        Output snapshot;
        snapshot.name = output.name;
        snapshot.enabled = output.original.enabled.value_or(true);
        snapshot.position = output.original.position.value_or(QPoint());
        snapshot.priority = output.original.priority.value_or(0);
        physical.push_back(snapshot);
    }
    return physical;
}

std::optional<KRdp::OutputRestoreJournal::Entry> ownEntry()
{
    for (const auto &entry : KRdp::OutputRestoreJournal().entries()) {
        if (entry.owner == GuardOwner && entry.pid == qint64(getpid())) return entry;
    }
    return std::nullopt;
}

void releaseOwnEntry()
{
    QString error;
    if (!KRdp::OutputRestoreJournal().release(GuardOwner, qint64(getpid()), &error)) {
        qWarning().noquote() << "Cannot update the output-restore journal:" << error;
    }
}
}

PhysicalOutputGuard::PhysicalOutputGuard(QObject *parent)
    : QObject(parent)
{
    m_retryTimer.setSingleShot(true);
    m_retryTimer.setInterval(RestoreRetryMs);
    connect(&m_retryTimer, &QTimer::timeout, this, [this]() {
        m_retrying = true;
        restore();
        m_retrying = false;
    });
}

PhysicalOutputGuard::~PhysicalOutputGuard()
{
    if (m_held) {
        qWarning() << "Physical outputs still replaced at shutdown; restoring";
        restore();
    }
}

bool PhysicalOutputGuard::available() const
{
    return !QStandardPaths::findExecutable(KscreenDoctor).isEmpty();
}

bool PhysicalOutputGuard::run(const QStringList &args, QByteArray *output)
{
    StallPhase stallPhase("PhysicalOutputGuard::run (kscreen-doctor)");
    QProcess process;
    process.setProgram(KscreenDoctor);
    process.setArguments(args);
    process.start();
    if (!process.waitForFinished(KscreenTimeoutMs)) {
        if (process.error() == QProcess::FailedToStart) {
            qWarning() << "kscreen-doctor" << args.join(u' ') << "could not be started:" << process.errorString();
            return false;
        }
        process.kill();
        process.waitForFinished(1000);
        qWarning() << "kscreen-doctor" << args.join(u' ') << "timed out";
        return false;
    }
    const QByteArray errors = process.readAllStandardError().trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        qWarning() << "kscreen-doctor" << args.join(u' ') << "failed:" << errors;
        return false;
    }
    // Exit 0 says nothing about whether the change was applied; the refusal
    // reason, if any, is only ever on stderr.
    if (!errors.isEmpty()) {
        qDebug() << "kscreen-doctor" << args.join(u' ') << "said:" << errors;
    }
    if (output) {
        *output = process.readAllStandardOutput();
    }
    return true;
}

QVector<Output> PhysicalOutputGuard::current(QString *error)
{
    QByteArray json;
    if (!run({u"-j"_s}, &json)) {
        if (error) {
            *error = u"kscreen-doctor -j failed"_s;
        }
        return {};
    }
    return parse(json, error);
}

bool PhysicalOutputGuard::snapshot()
{
    if (m_held) {
        // The physical outputs are still (or may still be) replaced by an
        // earlier session whose restore did not verify; what -j reports now
        // is that state, not the user's layout, and snapshotting it would
        // make "restore" mean "put the monitors back off". Checked before
        // anything is cleared: the snapshot being held is the only thing
        // the pending retry, the tray action and the teardown can restore
        // from (Task 6c review, Critical 1).
        qWarning() << "Cannot snapshot the physical outputs: the previous replace is not verifiably restored yet";
        return false;
    }
    // Never keep a previous session's list around: a failed read here must
    // leave hasSnapshot() false, or a replace would run on stale outputs
    // with no state file behind it.
    m_physical.clear();
    QString error;
    const auto outputs = current(&error);
    if (outputs.isEmpty()) {
        qWarning() << "Cannot snapshot the physical outputs:" << error;
        return false;
    }
    m_physical = physicalOnly(outputs);
    if (m_physical.isEmpty()) {
        qWarning() << "No physical outputs to snapshot";
        return false;
    }
    const QRect enabled = enabledUnion(m_physical);
    if (!enabled.isValid()) {
        // Every physical output is off (a DPMS-off console does not do this;
        // a leftover replace from another instance does). Restoring this
        // would be a no-op and the extend anchor derived from it is garbage.
        qWarning() << "Cannot snapshot the physical outputs: none of them is enabled";
        m_physical.clear();
        return false;
    }
    // The state file is written by applyReplace(), just before the first
    // mutation, so a crash during an extend session (which never touches the
    // physical outputs) has nothing to restore at the next start.
    qInfo() << "Physical outputs snapshot:" << m_physical.size() << "outputs, enabled union" << enabled;
    return true;
}

bool PhysicalOutputGuard::writeStateFile() const
{
    // Atomic (temporary file, fsync, rename): a crash can no longer leave a
    // truncated file where the snapshot of switched-off monitors used to be.
    QString error;
    if (!KRdp::OutputRestoreJournal().hold(toEntry(m_physical, qint64(getpid())), &error)) {
        qWarning().noquote() << "Cannot write the output-restore journal:" << error;
        return false;
    }
    return true;
}

bool PhysicalOutputGuard::hasSnapshot() const
{
    return !m_physical.isEmpty();
}

bool PhysicalOutputGuard::held() const
{
    return m_held;
}

QVector<Output> PhysicalOutputGuard::physicalOutputs() const
{
    return m_physical;
}

bool PhysicalOutputGuard::applyReplace(const QVector<Placement> &virtualOutputs, const QString &primaryVirtualName)
{
    StallPhase stallPhase("PhysicalOutputGuard::applyReplace");
    if (!hasSnapshot()) {
        qWarning() << "applyReplace without a snapshot; refusing to touch the physical outputs";
        return false;
    }
    if (virtualOutputs.isEmpty()) {
        // Nothing would be left enabled; never ask for that, whatever KWin
        // would make of it.
        qWarning() << "applyReplace with no virtual output; refusing to disable the physical outputs";
        return false;
    }

    // Settle before touching anything. When the panels have been in standby,
    // creating the virtual output (and the display wake at connect, when it
    // is on) makes KWin remove and re-add the physical outputs over ~3.5 s;
    // a disable issued in that gap is refused ("Output ... not found") and
    // a read-back cannot tell an absent output from a disabled one, so the
    // replace was reported applied while the panels came back lit (hw
    // standby batch v6c, finding F). Nothing has been mutated on a timeout,
    // so nothing is held: the caller continues as extend.
    if (!waitForPhysical(m_physical, SettleGoal::Present)) {
        qWarning() << "Physical outputs not all present within" << SettleTimeoutMs
                   << "ms of the virtual output appearing (the compositor is still re-adding them); not replacing them";
        return false;
    }

    // No state file, no replace: without crash recovery a crash here could
    // leave the monitors off for good, so the caller stays on extend.
    if (!writeStateFile()) {
        qWarning() << "Refusing to replace the physical outputs without crash recovery";
        return false;
    }

    // From here on the physical outputs may have been touched, so the
    // destructor restores even if this call ends up reporting failure.
    m_held = true;

    // kscreen-doctor exits 0 whether or not it applied anything, so the
    // read-back is what tells a refused change from an applied one.
    // The physical outputs are parked beside the virtual ones first and
    // disabled in a second call (replaceParkArgs(): a single call that moves
    // the virtual output and disables the physical one stalls an open
    // Chrome's frame callbacks).
    bool parked = run(replaceParkArgs(m_physical, virtualOutputs, primaryVirtualName));
    if (parked) {
        QThread::msleep(ParkSettleMs);
        parked = run(replaceArgs(m_physical, {}, QString()));
    }
    if (!parked) {
        qInfo() << "Combined replace did not run; applying in two steps";
        if (!applyReplaceInTwoSteps(virtualOutputs, primaryVirtualName)) {
            return false;
        }
    }
    if (!settleReplace(virtualOutputs, primaryVirtualName)) {
        return false;
    }
    qInfo() << "Physical outputs replaced by" << virtualOutputs.size() << "virtual output(s)";
    return true;
}

bool PhysicalOutputGuard::beginLayoutControl()
{
    if (m_held && m_layoutControl && hasSnapshot()) {
        // Already ours (a later apply of the same layout session): the
        // snapshot on file is the layout to restore, and it is not retaken.
        return true;
    }
    if (m_held) {
        // A configured virtual session's replace holds the outputs (or its
        // restore is still unverified). Its teardown restores its snapshot
        // and drops the state file; layout control must not build on top
        // of that, and must not adopt a snapshot it did not take.
        qWarning() << "Layout control refused: the physical outputs are held by a configured virtual-monitor session";
        return false;
    }
    if (!available()) {
        qWarning() << "kscreen-doctor not found; layout control cannot change the physical outputs";
        return false;
    }
    // snapshot() refuses while a previous restore is unverified (m_held
    // without a snapshot only happens after that), and when nothing is
    // enabled to come back to.
    if (!snapshot()) {
        return false;
    }
    // No state file, no hold: same rule as applyReplace().
    if (!writeStateFile()) {
        qWarning() << "Refusing layout control without crash recovery";
        m_physical.clear();
        return false;
    }
    m_held = true;
    m_layoutControl = true;
    qInfo() << "Layout control: physical outputs held (snapshot on file)";
    return true;
}

bool PhysicalOutputGuard::cancelLayoutControl()
{
    if (!m_held || !m_layoutControl) {
        return false;
    }
    m_held = false;
    m_layoutControl = false;
    m_physical.clear();
    releaseOwnEntry();
    qInfo() << "Layout control cancelled before any output change; snapshot and state file dropped, nothing to restore";
    return true;
}

bool PhysicalOutputGuard::applyReplaceInTwoSteps(const QVector<Placement> &virtualOutputs, const QString &primaryVirtualName)
{
    // kscreen may refuse the combined change (priorities colliding with
    // outputs that are being disabled in the same config). The virtual
    // outputs already exist and are enabled, so disabling the physical ones
    // first never leaves KWin without an enabled output, and the virtual
    // outputs are placed and prioritised only once nothing is left for them
    // to overlap.
    return run(replaceArgs(m_physical, {}, QString())) && run(positionArgs(virtualOutputs, primaryVirtualName, 1));
}

bool PhysicalOutputGuard::settleReplace(const QVector<Placement> &virtualOutputs, const QString &primaryVirtualName)
{
    // Applied means: every physical output of the snapshot is present in
    // the read-back AND disabled. One that is absent may be a churn that
    // started after the pre-settle; give it ReplaceSettleMs to come back,
    // then require it disabled. One that is present but enabled - the
    // combined change was refused, or the re-add brought it back enabled
    // (KWin replays the stored arrangement, and the virtual output's place
    // with it) - gets the two-step form re-issued, once.
    QElapsedTimer timer;
    timer.start();
    bool reissued = false;
    for (;;) {
        const auto now = current();
        if (!now.isEmpty() && allPresentAndDisabled(m_physical, now)) {
            return true;
        }
        if (!now.isEmpty() && allPresent(m_physical, now)) {
            if (reissued) {
                qWarning() << "replace policy applied but a physical output is still enabled:" << now;
                return false;
            }
            reissued = true;
            qInfo() << "Physical outputs present but not all disabled after the replace; applying in two steps";
            if (!applyReplaceInTwoSteps(virtualOutputs, primaryVirtualName)) {
                return false;
            }
            // The two-step form's own read-back decides; no pause needed.
            continue;
        }
        if (timer.elapsed() >= ReplaceSettleMs) {
            qWarning() << "replace policy applied but a physical output has not come back within" << ReplaceSettleMs
                       << "ms to be verified disabled (compositor churn); the physical outputs may be in any state:" << now;
            return false;
        }
        QThread::msleep(SettlePollMs);
    }
}

bool PhysicalOutputGuard::waitForPhysical(const QVector<Output> &physical, SettleGoal goal)
{
    StallPhase stallPhase("PhysicalOutputGuard::waitForPhysical");
    // Blocking on purpose: the callers (the replace, teardown, takeover, the
    // retry, the start-up restore) must not run the event loop here, or
    // cursor samples, input and a connection's destruction would re-enter
    // them mid-change.
    QElapsedTimer timer;
    timer.start();
    qint64 stableSince = -1;
    bool reapplied = false;
    bool churned = false;
    for (;;) {
        const auto now = current();
        const bool good = !now.isEmpty() && (goal == SettleGoal::Present ? allPresent(physical, now) : matches(physical, now));
        if (good) {
            if (stableSince < 0) {
                stableSince = timer.elapsed();
            }
            if (timer.elapsed() - stableSince >= SettleStableMs) {
                if (churned) {
                    qInfo() << "Physical outputs settled after" << timer.elapsed() << "ms";
                }
                return true;
            }
        } else {
            churned = true;
            stableSince = -1;
            if (timer.elapsed() >= SettleTimeoutMs) {
                return false;
            }
            // Back, but not as snapshotted: the re-add replayed a stored
            // arrangement (the virtual output on top, say). Nothing is still
            // missing, so the command applies now; once, so a layout KWin
            // keeps overriding ends in a timeout rather than a fight, and
            // not on the first read-back, which the enable itself answers.
            // Only when restoring: before a replace, present is all that
            // is asked for.
            if (goal == SettleGoal::Matching && !reapplied && timer.elapsed() >= SettlePollMs && !now.isEmpty() && allPresent(physical, now)) {
                reapplied = true;
                qInfo() << "Physical outputs are back but not as snapshotted; re-applying the restore";
                if (!run(restoreArgs(physical))) {
                    return false;
                }
            }
        }
        QThread::msleep(SettlePollMs);
    }
}

PhysicalOutputGuard::RestoreOutcome PhysicalOutputGuard::restoreSnapshot(const QVector<Output> &physical)
{
    RestoreOutcome outcome;
    if (physical.isEmpty()) {
        outcome.presentVerified = true;
        outcome.verified = true;
        return outcome;
    }
    // kscreen-doctor refuses the whole command when any named output is
    // absent ("Output ... not found", nothing applied), so a snapshotted
    // monitor that dropped HPD mid-session (power button, KVM, cable) would
    // keep the present one dark too. Restore what is there; report the rest
    // and stay held for it. A failed read-back falls back to the full
    // command: there is nothing to intersect with.
    const auto now = current();
    outcome.present = now.isEmpty() ? physical : presentSubset(physical, now);
    outcome.missing = now.isEmpty() ? QVector<Output>() : missingSubset(physical, now);
    if (outcome.present.isEmpty()) {
        qWarning() << "None of the snapshotted physical outputs is connected:" << names(outcome.missing) << "- nothing to restore right now";
        return outcome;
    }
    if (!outcome.missing.isEmpty()) {
        qWarning() << "Snapshotted physical output(s) not connected:" << names(outcome.missing) << "- restoring the rest:" << names(outcome.present);
    }
    if (!run(restoreArgs(outcome.present))) {
        return outcome;
    }
    // The enable command is accepted at once, but a panel that was in
    // standby makes KWin remove the output and re-add it a few seconds
    // later, replaying whatever arrangement it has stored for the set that
    // reappears. Verifying on the first read-back races that (hw batch v6,
    // findings A/B); wait until the snapshot is back and stays back.
    outcome.presentVerified = waitForPhysical(outcome.present, SettleGoal::Matching);
    outcome.verified = outcome.presentVerified && outcome.missing.isEmpty();
    return outcome;
}

bool PhysicalOutputGuard::restore()
{
    StallPhase stallPhase("PhysicalOutputGuard::restore");
    if (m_held && !hasSnapshot()) {
        // Should be unreachable (snapshot() refuses while held), but the
        // consequence of getting here would be monitors that stay off while
        // every recovery path reports success, so never report success on
        // the flag alone: fall back to the state file applyReplace() wrote.
        if (const auto entry = ownEntry()) {
            m_physical = fromEntry(*entry);
        }
        if (!hasSnapshot()) {
            qCritical().noquote() << "Physical outputs are held but the snapshot is gone and" << KRdp::OutputRestoreJournal::defaultPath() << "is unreadable; run:" << FallbackRecovery
                                  << "(Steve's layout)";
            return false;
        }
        qWarning() << "Physical outputs held with no snapshot in memory; restoring from" << KRdp::OutputRestoreJournal::defaultPath();
    }
    if (!hasSnapshot()) {
        return true;
    }
    const auto outcome = restoreSnapshot(m_physical);
    if (outcome.verified) {
        m_held = false;
        m_layoutControl = false;
        // A retry still pending from an earlier failure has nothing left to do.
        m_retryTimer.stop();
        // The snapshot is spent: the next session takes its own, and nothing
        // may restore this one again over a layout the user changed since.
        m_physical.clear();
        releaseOwnEntry();
        qInfo() << "Physical outputs restored";
        return true;
    }

    // Still held: the enable ran but the outputs did not come back as
    // snapshotted within the settle budget (or the command failed), or a
    // snapshotted output is not connected. The manual command names only
    // what is connected - kscreen-doctor would refuse the rest - and the
    // missing outputs get their own command for when they are back.
    const QString recovery = u"kscreen-doctor "_s + restoreArgs(outcome.present.isEmpty() ? m_physical : outcome.present).join(u' ');
    QString why = u"not back within %1 ms"_s.arg(SettleTimeoutMs);
    if (!outcome.missing.isEmpty()) {
        const QString presentNames = names(outcome.present).join(u", ");
        const QString missingNames = names(outcome.missing).join(u", ");
        if (outcome.present.isEmpty()) {
            why = u"none of %1 is connected"_s.arg(missingNames);
        } else if (outcome.presentVerified) {
            why = u"%1 restored, but %2 not connected"_s.arg(presentNames, missingNames);
        } else {
            why = u"%1 not back within %2 ms and %3 not connected"_s.arg(presentNames).arg(SettleTimeoutMs).arg(missingNames);
        }
        why += u"; once reconnected run: kscreen-doctor "_s + restoreArgs(outcome.missing).join(u' ');
    }
    if (m_retrying) {
        qCritical().noquote() << u"Physical outputs still not restored after the retry (%1). Run:"_s.arg(why) << recovery;
    } else if (!m_retryTimer.isActive()) {
        qCritical().noquote() << u"Physical outputs NOT restored (%1); retrying in"_s.arg(why) << RestoreRetryMs << "ms. Manual recovery:" << recovery;
        m_retryTimer.start();
    } else {
        qCritical().noquote() << u"Physical outputs NOT restored (%1); a retry is already pending. Manual recovery:"_s.arg(why) << recovery;
    }
    return false;
}

bool PhysicalOutputGuard::release()
{
    if (m_held) {
        return restore();
    }
    if (hasSnapshot()) {
        // No state file to remove: only applyReplace() and beginLayoutControl() write one.
        m_physical.clear();
        qInfo() << "Physical outputs were never replaced; snapshot dropped, layout left as it is";
    }
    return true;
}
