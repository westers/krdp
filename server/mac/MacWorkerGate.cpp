// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacWorkerGate.h"

#include <QDebug>
#include <QFile>

#include <cerrno>
#include <csignal>
#include <cstring>

#include <fcntl.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ConsoleWorkerEndpoint.h"

namespace KRdp
{
MacWorkerGate::MacWorkerGate(QString directory, uid_t directoryOwner, PeerCheck check, QObject *parent)
    : QObject(parent)
    , m_directory(std::move(directory))
    , m_owner(directoryOwner)
    , m_check(std::move(check))
{
    m_exitPoll.setInterval(100);
    connect(&m_exitPoll, &QTimer::timeout, this, &MacWorkerGate::checkExit);
}

MacWorkerGate::~MacWorkerGate()
{
    m_notifier.reset();
    if (m_listener >= 0) ::close(m_listener);
    if (m_kqueue >= 0) ::close(m_kqueue);
    m_socketDirectory.close();
}

QString MacWorkerGate::socketPath() const
{
    return m_directory + QStringLiteral("/worker.sock");
}

bool MacWorkerGate::listen(QString *error)
{
    const QByteArray directory = QFile::encodeName(m_directory);
    if (::mkdir(directory.constData(), 0755) == 0) {
        // The service umask must not narrow it: the console user has to reach the socket.
        ::chmod(directory.constData(), 0755);
    } else if (errno != EEXIST) {
        if (error) *error = QStringLiteral("cannot create %1: %2").arg(m_directory, QString::fromLocal8Bit(std::strerror(errno)));
        return false;
    }
    const uid_t owner = m_owner;
    if (!m_socketDirectory.openIf(socketPath(),
                                  [owner](const struct stat &info) {
                                      return WorkerSocketBinding::serviceDirectoryAcceptable(info, owner);
                                  },
                                  QStringLiteral("%1 is not owned by the service, or others may write to it").arg(m_directory),
                                  error)) {
        return false;
    }
    m_listener = m_socketDirectory.bindListening(error);
    if (m_listener < 0) return false;
    m_notifier = std::make_unique<QSocketNotifier>(m_listener, QSocketNotifier::Read);
    connect(m_notifier.get(), &QSocketNotifier::activated, this, &MacWorkerGate::accept);
    return true;
}

bool MacWorkerGate::await(const ConsoleHandoff::Target &target, ConsoleWorkerEndpoint &endpoint, QString *launchName, QString *error)
{
    const QString name = QStringLiteral("launchd-%1").arg(++m_launches);
    if (!endpoint.expect(name, target, helloToken(), error)) return false;
    // A launch still in progress is replaced: its worker is told to stop and its watch is released, so it is not
    // left running unnoticed. Its exit is reported under its own name.
    const QString previous = m_launchName;
    if (!previous.isEmpty()) {
        if (m_pid > 0 && !pollExit()) ::kill(m_pid, SIGTERM);
        if (!m_launchName.isEmpty()) finishLaunch();
        QMetaObject::invokeMethod(this, [this, previous] { Q_EMIT workerExited(previous); }, Qt::QueuedConnection);
    }
    m_lastRefusal.clear();
    m_endpoint = &endpoint;
    m_target = target;
    m_launchName = name;
    if (launchName) *launchName = name;
    return true;
}

void MacWorkerGate::accept()
{
    const int fd = ::accept(m_listener, nullptr, nullptr);
    if (fd < 0) {
        const int reason = errno;
        if (reason == EAGAIN || reason == EWOULDBLOCK || reason == EINTR || reason == ECONNABORTED) return;
        // Out of descriptors or memory: the listener stays readable, so stop watching it for a moment.
        m_notifier->setEnabled(false);
        logRefusal(QStringLiteral("cannot accept (%1)").arg(QString::fromLocal8Bit(std::strerror(reason))));
        QTimer::singleShot(1000, this, [this] {
            if (m_notifier) m_notifier->setEnabled(true);
        });
        return;
    }
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    QString why;
    const auto peer = PeerCodeCheck::peerOf(fd);
    int watch = -1;
    if (!m_endpoint || m_launchName.isEmpty()) {
        why = QStringLiteral("no worker is expected");
    } else if (m_pid > 0) {
        why = QStringLiteral("a worker is already attached");
    } else if (!peer || peer->uid != m_target.uid) {
        why = QStringLiteral("it does not run as the console user");
    } else if (!m_check) {
        why = QStringLiteral("no code check is configured");
    } else if ((watch = watchProcess(peer->pid)) < 0) {
        // Watched before it is judged, so nothing that happens to this process after the check goes unseen.
        why = QStringLiteral("it cannot be watched");
    } else if (!m_check(*peer, &why)) {
        if (why.isEmpty()) why = QStringLiteral("its code signature was refused");
    } else {
        m_kqueue = watch;
        watch = -1;
        if (!m_endpoint->adopt(fd)) { // owns fd from here, success or not
            ::close(m_kqueue);
            m_kqueue = -1;
            logRefusal(QStringLiteral("the broker did not take the connection"));
            return;
        }
        m_pid = peer->pid;
        m_lastRefusal.clear();
        m_exitPoll.start();
        qInfo() << "Console worker connected: pid" << peer->pid << "uid" << peer->uid;
        Q_EMIT workerAttached(m_launchName);
        return;
    }
    if (watch >= 0) ::close(watch);
    ::close(fd);
    logRefusal(why);
}

int MacWorkerGate::watchProcess(pid_t pid)
{
    const int queue = ::kqueue();
    if (queue < 0) return -1;
    ::fcntl(queue, F_SETFD, FD_CLOEXEC);
    // NOTE_EXEC: the admitted program turning into another one ends the admission as much as an exit does.
    struct kevent change {};
    EV_SET(&change, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT | NOTE_EXEC, 0, nullptr);
    if (::kevent(queue, &change, 1, nullptr, 0, nullptr) != 0) { // ESRCH: already gone
        ::close(queue);
        return -1;
    }
    return queue;
}

bool MacWorkerGate::pollExit()
{
    if (m_kqueue < 0) return false;
    struct kevent event {};
    const timespec now{0, 0};
    const int count = ::kevent(m_kqueue, nullptr, 0, &event, 1, &now);
    if (count == 0) return false;
    if (count < 0 && errno == EINTR) return false;
    // An event is an exit or an exec. An error result (ESRCH: the process is gone) or a failed kevent cannot show
    // that the process is still the admitted one, so it also ends the launch.
    if (count < 0 || (event.flags & EV_ERROR)) {
        const int reason = count < 0 ? errno : int(event.data);
        if (reason != ESRCH) qWarning() << "Console worker watch failed:" << std::strerror(reason) << "- ending the launch";
    }
    finishLaunch();
    return true;
}

void MacWorkerGate::checkExit()
{
    const QString name = m_launchName;
    if (pollExit()) Q_EMIT workerExited(name);
}

void MacWorkerGate::signalWorker(const QString &launchName, int signal)
{
    if (launchName != m_launchName || m_launchName.isEmpty()) return;
    if (m_pid > 0) {
        // Never signal a process that already left: its pid may belong to someone else by now.
        if (pollExit()) {
            QMetaObject::invokeMethod(this, [this, launchName] { Q_EMIT workerExited(launchName); }, Qt::QueuedConnection);
            return;
        }
        ::kill(m_pid, signal);
        return;
    }
    // Nothing ever connected: there is no process to wait for.
    finishLaunch();
    QMetaObject::invokeMethod(this, [this, launchName] { Q_EMIT workerExited(launchName); }, Qt::QueuedConnection);
}

void MacWorkerGate::finishLaunch()
{
    m_exitPoll.stop();
    if (m_kqueue >= 0) ::close(m_kqueue);
    m_kqueue = -1;
    m_pid = 0;
    m_launchName.clear();
    m_endpoint = nullptr;
    m_target = {};
}

void MacWorkerGate::logRefusal(const QString &why)
{
    if (why == m_lastRefusal) return; // a rejected worker retries every second
    m_lastRefusal = why;
    qWarning().noquote() << "Refused a worker connection:" << why;
}
}
