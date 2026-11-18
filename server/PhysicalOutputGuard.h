// SPDX-FileCopyrightText: 2026 KDE Contributors
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include "OutputSnapshot.h"

/**
 * Switches Steve's physical monitors off while a virtual-monitor session runs
 * (`VirtualMonitorPolicy=replace`) and puts them back exactly as they were,
 * using `kscreen-doctor` as a child process (OPT-041).
 *
 * Every mutation is one kscreen-doctor invocation followed by a read-back and
 * comparison against the snapshot, so a failure is a logged fact, not a
 * silent wrong layout. applyReplace() writes the snapshot as an entry of the
 * shared output-restore journal (OutputRestoreJournal,
 * `$XDG_STATE_HOME/krdp/output-restore.json`, written atomically) just before
 * its first mutation, so the entry exists exactly while the physical outputs
 * are held. After a crash the Console worker replays the whole journal itself
 * (OutputRestoreJournal::replay) before it reports Ready.
 *
 * All calls are synchronous on the main thread (a kscreen-doctor run takes
 * well under a second); the only asynchronous part is the single retry a
 * failed restore schedules.
 */
class PhysicalOutputGuard : public QObject
{
    Q_OBJECT
public:
    explicit PhysicalOutputGuard(QObject *parent = nullptr);
    ~PhysicalOutputGuard() override;

    bool available() const;
    /**
     * Read the physical outputs as they are now, as the layout to restore.
     * Refused (false, logged) while a previous replace is not verifiably
     * restored yet, and when no physical output is enabled; neither is a
     * layout the user wants back. Writes no state file: applyReplace() does.
     */
    bool snapshot();
    bool hasSnapshot() const;
    /**
     * Whether the physical outputs were, or may have been, changed by
     * applyReplace() (or beginLayoutControl()) and not
     * verifiably restored since: the state in which release() restores and
     * a console takeover has something to give back.
     */
    bool held() const;
    QVector<KRdp::OutputSnapshot::Output> physicalOutputs() const;

    /**
     * Disable the physical outputs in favour of \a virtualOutputs. Waits
     * first for every snapshotted physical output to be present and to stay
     * present (creating the virtual output can make KWin remove and re-add
     * them), and counts as applied only when every one of them reads back
     * present AND disabled. False without a mutation (not held) when the
     * outputs never settled; false while held when the disable was issued
     * but could not be verified, in which case release() restores.
     */
    bool applyReplace(const QVector<KRdp::OutputSnapshot::Placement> &virtualOutputs, const QString &primaryVirtualName);
    /**
     * `KRDPCTL` layout control (OPT-044): the executor is about to change
     * the physical outputs (or add virtual outputs beside them). Takes the
     * snapshot and writes the state file NOW, before any virtual output is
     * created (KWin may replay a remembered arrangement the moment one
     * appears, and that must never become the layout to restore), and holds
     * from here on, so release() restores whatever the executor does later
     * and a crash restores at the next start. Idempotent while held by a
     * previous call. False, logged, when refused: no kscreen-doctor, a
     * previous session's unverified restore still pending, or nothing
     * enabled to snapshot.
     */
    bool beginLayoutControl();
    /**
     * Layout control gave up before it changed anything: the apply that
     * took the hold with beginLayoutControl() was aborted before any
     * kscreen-doctor mutation (the displays never settled, or the session
     * type cannot create outputs). The physical outputs are still exactly
     * as snapshotted, so there is nothing to restore: the snapshot, the
     * hold and the state file are simply dropped, with no process run. The
     * CALLER vouches that nothing was mutated; a hold that is not layout
     * control's, or none, is left alone (false).
     */
    bool cancelLayoutControl();
    /**
     * Put the physical outputs back as snapshotted and wait for them to
     * settle (a panel that was in standby makes KWin remove and re-add the
     * output a few seconds after it is enabled), verified by read-back once
     * the snapshot has held still. A verified restore drops the snapshot and
     * the state file. Blocks the
     * caller for the settle wait (bounded, a few seconds); an unverified
     * restore keeps the outputs held and schedules one retry.
     */
    bool restore();
    /**
     * End of a virtual session: restore() if the physical outputs were (or
     * may have been) touched by applyReplace(), otherwise just drop the
     * snapshot and its state file without running kscreen-doctor, so an
     * extend session leaves whatever the user changed meanwhile alone.
     */
    bool release();

private:
    static bool run(const QStringList &args, QByteArray *output = nullptr);
    static QVector<KRdp::OutputSnapshot::Output> current(QString *error = nullptr);
    /** What restoreSnapshot() did: the connected subset it enabled (as snapshotted) and what it could not name. */
    struct RestoreOutcome {
        /** Every snapshotted output was connected, enabled and settled. */
        bool verified = false;
        /** The connected subset settled as snapshotted (even if others are missing). */
        bool presentVerified = false;
        QVector<KRdp::OutputSnapshot::Output> present;
        QVector<KRdp::OutputSnapshot::Output> missing;
    };
    static RestoreOutcome restoreSnapshot(const QVector<KRdp::OutputSnapshot::Output> &physical);
    /** What waitForPhysical() waits for. */
    enum class SettleGoal {
        /** Every physical output of the snapshot is present, whatever its state (before a replace). */
        Present,
        /** Every physical output of the snapshot is present and as snapshotted (after a restore). */
        Matching,
    };
    /** Poll until \a physical meets \a goal and has for a stability window; false on timeout. */
    static bool waitForPhysical(const QVector<KRdp::OutputSnapshot::Output> &physical, SettleGoal goal);
    /** The disable-then-place form of the replace, for when kscreen refuses the combined change. */
    bool applyReplaceInTwoSteps(const QVector<KRdp::OutputSnapshot::Placement> &virtualOutputs, const QString &primaryVirtualName);
    /** Poll until every snapshotted physical output reads back present and disabled; re-issues the two-step form once. */
    bool settleReplace(const QVector<KRdp::OutputSnapshot::Placement> &virtualOutputs, const QString &primaryVirtualName);
    /** Write the snapshot (and this PID) to the output-restore journal; false, logged, on failure. */
    bool writeStateFile() const;

    QVector<KRdp::OutputSnapshot::Output> m_physical;
    bool m_held = false;
    // The hold is layout control's (beginLayoutControl()); cleared with
    // m_held. A configured virtual session's replace never sets it, which is
    // how the two are kept from adopting each other's snapshot.
    bool m_layoutControl = false;
    // The single retry a failed restore() schedules; stopped by a verified
    // restore so it cannot fire afterwards.
    QTimer m_retryTimer;
    bool m_retrying = false;
};
