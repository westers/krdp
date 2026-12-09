// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QObject>
#include <QPointer>
#include <QSocketNotifier>
#include <QTimer>

#include <functional>
#include <memory>

#include "ConsoleHandoff.h"
#include "PeerCodeCheck.h"
#include "WorkerSocketBinding.h"

namespace KRdp
{
class ConsoleWorkerEndpoint;

/**
 * Admission of the capture worker on macOS. launchd starts the worker in the user's session; the worker connects
 * here. A connection is handed to the broker's endpoint only while the broker expects a worker, from the console
 * user's uid, and from a process that satisfies the paired worker's code signature. Anyone else is closed without
 * touching the broker's state: the socket is open to every local account.
 */
class MacWorkerGate : public QObject
{
    Q_OBJECT
public:
    /** The fixed token a launchd-started worker puts in its Hello; the signature check is what authenticates it. */
    static QByteArray helloToken() { return QByteArrayLiteral("farside-launchd-worker"); }

    using PeerCheck = std::function<bool(const PeerCodeCheck::Peer &, QString *why)>;

    /** \a directory is created when missing and must belong to \a directoryOwner (root) and be writable by nobody else. */
    MacWorkerGate(QString directory, uid_t directoryOwner, PeerCheck check, QObject *parent = nullptr);
    ~MacWorkerGate() override;

    QString socketPath() const;
    bool listen(QString *error);
    /** ConsoleHostController::WorkerLauncher::await. */
    bool await(const ConsoleHandoff::Target &target, ConsoleWorkerEndpoint &endpoint, QString *launchName, QString *error);
    /** ConsoleHostController::WorkerLauncher::signal. With no worker attached the launch is reported exited. */
    void signalWorker(const QString &launchName, int signal);

Q_SIGNALS:
    void workerExited(const QString &launchName);
    /** A worker passed every check and was handed to the endpoint. */
    void workerAttached(const QString &launchName);

private:
    void accept();
    void checkExit();
    /** Registers an exit/exec watch on \a pid; returns the kqueue descriptor, or -1 (also when the process is gone). */
    static int watchProcess(pid_t pid);
    /** True, and the launch finished, when the attached process has exited or exec'd. */
    bool pollExit();
    void finishLaunch();
    void logRefusal(const QString &why);

    QString m_directory;
    uid_t m_owner;
    PeerCheck m_check;
    WorkerSocketBinding::Directory m_socketDirectory;
    int m_listener = -1;
    std::unique_ptr<QSocketNotifier> m_notifier;
    QPointer<ConsoleWorkerEndpoint> m_endpoint;
    ConsoleHandoff::Target m_target;
    QString m_launchName;
    quint64 m_launches = 0;
    pid_t m_pid = 0;
    int m_kqueue = -1;
    QTimer m_exitPoll;
    QString m_lastRefusal;
};
}
