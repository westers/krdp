// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once
#include "VirtualSessionGuardianClient.h"
#include <memory>
#include <optional>
#include <QVector>
#include <QPoint>
#include <QSize>

namespace KRdp {
/** Root-service launch intent, persisted BEFORE spawn. Never proof of liveness.
 * Immutable per desktop: uncertain state cannot overwrite credentials or spawn
 * a replacement. Recovery must match boot and authenticate guardian + capture.
 * No client-supplied paths, commands, PIDs or environment are persisted.
 */
class VirtualSessionJournal {
public:
    struct Record {
        struct InitialOutput {
            QPoint position;
            QSize pixels;
            qreal scale = 1;
            bool primary = false;
            bool operator==(const InitialOutput &) const = default;
        };
        quint32 uid = 0;
        QString session, launch, incarnation, boot;
        QByteArray token;
        // Empty means the exact legacy v1 single-output launch intent.
        QVector<InitialOutput> initialOutputs = {};
        bool valid() const;
        // Bounded canonical argv payload for the trusted launch chain only.
        QByteArray initialLayoutJson() const;
        VirtualSessionGuardianClient::Identity identity() const;
        QString workerSocket() const;
        bool operator==(const Record &) const = default;
    };
    ~VirtualSessionJournal();
    VirtualSessionJournal(const VirtualSessionJournal &) = delete;
    VirtualSessionJournal &operator=(const VirtualSessionJournal &) = delete;
    // Installer supplies /var/lib/farside/virtual-sessions, root:root 0700.
    // Exclusive nonblocking directory flock lasts until destruction.
    static std::unique_ptr<VirtualSessionJournal> open(QString *error = nullptr);
    // Independent root-service entry reads only its committed immutable intent,
    // without taking the broker's exclusive lease. Not permission to relaunch.
    // A retired intent (see retire()) never launches; teardown helpers that
    // must still finish a running desktop's cleanup pass allowRetired.
    static std::optional<Record> readLaunchIntent(const QString &session, QString *error = nullptr, bool allowRetired = false);
    // Same bounded canonical output schema used by the private worker at
    // startup; no journal access or root authority is involved.
    static std::optional<QVector<Record::InitialOutput>> parseInitialLayoutJson(const QByteArray &json);
    // Persist one-use launch consumption before any exec. Failure/uncertainty
    // leaves the marker; only explicit privileged reconciliation may remove it.
    static bool claimLaunch(const Record &expected, QString *error = nullptr);
    struct Keeper {
        pid_t pid = 0;
        quint64 startTicks = 0;
        quint64 pidInode = 0;
        bool operator==(const Keeper &) const = default;
    };
    // Keeper records its own birth identity durably BEFORE any PAM call.
    // Immutable, separate from broker recovery identity; never deleted here.
    static bool recordKeeper(const Record &expected, QString *error = nullptr);
    // Missing is distinct from malformed/uncertain. Neither supplies a PID.
    static std::optional<Keeper> readKeeper(const Record &expected, bool *missing, QString *error = nullptr);
    // Only called by that same keeper after successful PAM close + pam_end.
    static bool recordKeeperClosed(const Record &expected, QString *error = nullptr);
    // nullopt = unsafe/uncertain; false = no successful-close record.
    static std::optional<bool> keeperClosed(const Record &expected, const Keeper &keeper, QString *error = nullptr);
    // Trusted cleanup ONLY, after final process/keeper/logind proof (or proven
    // no-keeper boundary). Evidence of reconciliation, not graceful app exit
    // or permission to replay a launch. Existing/uncertain markers stay intact.
    static bool recordReconciled(const Record &expected, QString *error = nullptr);
    // nullopt = unsafe/malformed/mismatched; false = missing evidence.
    std::optional<bool> reconciled(const Record &expected, QString *error = nullptr) const;
    // Root ServiceOwner finished normally (result == 0). Independent of cleanup
    // proof; not inferred from guardian exit, and never permission to replay.
    static bool recordOrderedExit(const Record &expected, QString *error = nullptr);
    // Claim required even when marker is missing. nullopt = uncertain; false =
    // missing. Neither establishes an ordered outcome.
    std::optional<bool> orderedExit(const Record &expected, QString *error = nullptr) const;
    // Root broker lease + exact reconciliation required. Host must authorize
    // owner/current boot/Failed state (and distinguish first action from retry).
    // Durable acknowledgement only: never ordered exit, deletion or replay.
    bool recordDismissed(const Record &expected, QString *error = nullptr);
    // Byte validation only: nullopt = uncertain, false = missing. Not durability.
    std::optional<bool> dismissed(const Record &expected, QString *error = nullptr) const;
    // Revalidate reconciliation and exact dismissal, then fsync its file and
    // directory on EVERY call, including retries/recovery. False forbids retirement.
    bool durableDismissed(const Record &expected, QString *error = nullptr) const;
    bool insert(const Record &record, QString *error = nullptr);
    // AUD-FIX F5: move an intent the broker cannot adopt aside as
    // `.retired-<session>.json` (atomic rename, never deleted, markers kept).
    // records() skips it, so it no longer counts against any limit or blocks
    // recovery; the desktop's profile and runtime are not touched.
    bool retire(const Record &expected, QString *error = nullptr);
    std::optional<QVector<Record>> records(QString *error = nullptr) const;
private:
    friend class VirtualSessionJournalTest;
    friend class VirtualSessionHostControllerTest;
    VirtualSessionJournal(int directory, quint32 owner, bool writable) : m_directory(directory), m_owner(owner), m_writable(writable) {}
    static std::unique_ptr<VirtualSessionJournal> openAt(const QString &path, quint32 owner, QString *error, bool writable = true);
    // Falls back to the retired copy; *retired says which one was read.
    std::optional<Record> readRecord(const QString &session, QString *error, bool *retired = nullptr) const;
    bool claimRecord(const Record &expected, QString *error);
    bool hasClaim(const Record &expected) const;
    bool writeReconciled(const Record &expected, QString *error);
    bool writeOrderedExit(const Record &expected, QString *error);
    enum class Outcome { Reconciled, Ordered, Dismissed };
    bool writeOutcome(const Record &expected, Outcome outcome, QString *error);
    std::optional<bool> readOutcome(const Record &expected, Outcome outcome, QString *error, bool durable = false) const;
    bool writeKeeper(const Record &expected, const Keeper &keeper, QString *error);
    std::optional<Keeper> readKeeperRecord(const Record &expected, bool *missing, QString *error) const;
    bool writeKeeperClosed(const Record &expected, const Keeper &keeper, QString *error);
    std::optional<bool> readKeeperClosed(const Record &expected, const Keeper &keeper, QString *error) const;
    int m_directory;
    quint32 m_owner;
    bool m_writable;
};
}
