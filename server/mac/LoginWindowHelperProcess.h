// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The worker's side of the login-window input helper: one child process and its socket, with the watchdog and the reaping.
// Pure POSIX with the spawn injected, so Hal and the Mac test it with fake helper processes (no real input anywhere).
#pragma once

#include <QByteArray>
#include <QString>

#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "LoginWindowInputProtocol.h"

namespace KRdp::LoginWindowInput
{
/** What happened to one request: the helper posted it, the kernel refused it (the console user id changed), or no answer came (hung, dead, write failed). */
enum class Reply { Posted, Refused, Lost };

struct SpawnedHelper
{
    pid_t pid = 0;
    int fd = -1; ///< the worker's end of the socket pair: non-blocking, close-on-exec
};
/** The helper's argv: `<self> --login-window-input-helper <fd>`. */
inline std::vector<std::string> helperArguments(const std::string &self, int fd)
{
    return {self, "--login-window-input-helper", std::to_string(fd)};
}

/** The helper's whole environment: what it needs and nothing of the worker's (no HOME, no tokens, no Qt plugin paths). */
inline std::vector<std::string> helperEnvironment()
{
    return {"QT_ENABLE_REGEXP_JIT=0", "PATH=/usr/bin:/bin:/usr/sbin:/sbin"};
}

/** Starts one helper; nothing but 0, 1, 2 and the helper's end of the pair may cross the exec. Empty when it could not be started. */
using HelperSpawner = std::function<std::optional<SpawnedHelper>()>;
using WaitPid = std::function<pid_t(pid_t, int *, int)>;

struct HelperTimings
{
    int startMs = HelperStartTimeoutMs; ///< no ready byte in this long after the spawn: the start failed
    int ackMs = AckTimeoutMs; ///< no answer in this long: the helper is lost
    int termWaitMs = 200; ///< a polite stop waits this long after SIGTERM before SIGKILL
    int killWaitMs = 2000; ///< after SIGKILL the helper is waited for this long; then it is remembered and reaped later
};

class HelperProcess
{
public:
    using Log = std::function<void(const QString &)>;
    using WaitFn = WaitPid;
    enum class How { Polite, Kill };

    HelperProcess(HelperSpawner spawner, Log log, HelperTimings timings = {}, WaitPid waitPid = {})
        : m_spawner(std::move(spawner))
        , m_log(std::move(log))
        , m_timings(timings)
        , m_waitPid(waitPid ? std::move(waitPid) : WaitPid([](pid_t pid, int *status, int options) { return ::waitpid(pid, status, options); }))
    {
    }
    HelperProcess(const HelperProcess &) = delete;
    HelperProcess &operator=(const HelperProcess &) = delete;
    ~HelperProcess() { stop(How::Polite); }

    /** True while the helper runs. A helper that ended is reaped here and logged by its exit status only. */
    bool running()
    {
        if (m_pid <= 0) return false;
        int status = 0;
        const pid_t done = m_waitPid(m_pid, &status, WNOHANG);
        if (done == 0) return true;
        m_lastEnd = done == m_pid ? exitText(status) : QStringLiteral("lost");
        m_log(QStringLiteral("the helper ended: %1").arg(m_lastEnd));
        closeConnection();
        m_pid = 0;
        return false;
    }

    bool start()
    {
        if (m_pid > 0) return true;
        const auto spawned = m_spawner();
        if (!spawned || spawned->pid <= 0 || spawned->fd < 0) {
            m_lastEnd = QStringLiteral("the helper could not be spawned");
            return false;
        }
        m_pid = spawned->pid;
        m_fd = spawned->fd;
        // A start (console wait, privilege drop, HID open) is judged by its own limit, not by the 400 ms of a post.
        pollfd waiting{m_fd, POLLIN, 0};
        int ready = 0;
        do {
            ready = ::poll(&waiting, 1, m_timings.startMs);
        } while (ready < 0 && errno == EINTR);
        quint8 byte = 0;
        bool timedOut = false;
        if (ready <= 0) {
            timedOut = true;
            m_log(QStringLiteral("the helper did not become ready within %1 ms").arg(m_timings.startMs));
        } else if (::read(m_fd, &byte, 1) != 1 || byte != ReadyByte) {
            m_log(QStringLiteral("the helper ended or sent something else instead of ready"));
        } else {
            return true;
        }
        stop(How::Kill); // a helper that already ended is reaped here and its exit text kept
        if (timedOut) m_lastEnd = QStringLiteral("no ready answer within %1 ms").arg(m_timings.startMs);
        else m_log(QStringLiteral("the helper's end: %1").arg(m_lastEnd.isEmpty() ? QStringLiteral("not reaped yet") : m_lastEnd));
        return false;
    }

    /** How the last helper ended (exit status or signal), or why a start failed; empty before any. */
    QString lastEnd() const { return m_lastEnd; }

    /** Sends one frame and waits up to ackMs for the one-byte answer. A bad answer, a short write or silence is Lost. */
    Reply sendAndWait(const Message &message)
    {
        if (m_fd < 0) return Reply::Lost;
        const QByteArray frame = encode(message);
#ifdef MSG_NOSIGNAL
        const int sendFlags = MSG_NOSIGNAL; // a dead helper must not kill the worker with SIGPIPE (macOS: SO_NOSIGPIPE on the socket, set at the spawn)
#else
        const int sendFlags = 0;
#endif
        const ssize_t written = ::send(m_fd, frame.constData(), size_t(frame.size()), sendFlags);
        if (written != ssize_t(frame.size())) {
            m_log(QStringLiteral("the write to the helper failed"));
            return Reply::Lost; // a short write loses the frame boundary: the caller replaces the helper
        }
        pollfd waiting{m_fd, POLLIN, 0};
        int ready = 0;
        do {
            ready = ::poll(&waiting, 1, m_timings.ackMs);
        } while (ready < 0 && errno == EINTR);
        if (ready <= 0) {
            m_log(QStringLiteral("the helper gave no answer within %1 ms").arg(m_timings.ackMs));
            return Reply::Lost;
        }
        quint8 answer = 0;
        if (::read(m_fd, &answer, 1) != 1) return Reply::Lost;
        if (answer == AckByte) return Reply::Posted;
        return answer == NackByte ? Reply::Refused : Reply::Lost;
    }

    /**
     * Ends the helper and reaps it. Polite: close the socket, SIGTERM, a short wait, then SIGKILL. Kill: SIGKILL at once (a hung or
     * untrusted helper). A helper that cannot be reaped within killWaitMs is remembered and reaped by reapAbandoned().
     */
    void stop(How how)
    {
        closeConnection();
        if (m_pid <= 0) return;
        bool reaped = false;
        if (how == How::Polite) {
            ::kill(m_pid, SIGTERM);
            reaped = waitFor(m_pid, m_timings.termWaitMs);
        }
        if (!reaped) {
            ::kill(m_pid, SIGKILL);
            reaped = waitFor(m_pid, m_timings.killWaitMs);
        }
        if (!reaped) {
            m_abandoned.push_back(m_pid);
            m_log(QStringLiteral("a helper could not be reaped yet; it is tried again"));
        }
        m_pid = 0;
    }

    void reapAbandoned()
    {
        for (auto it = m_abandoned.begin(); it != m_abandoned.end();) {
            int status = 0;
            if (m_waitPid(*it, &status, WNOHANG) != 0) it = m_abandoned.erase(it);
            else ++it;
        }
    }

    int abandonedCount() const { return int(m_abandoned.size()); }
    pid_t pid() const { return m_pid; }

    static QString exitText(int status)
    {
        if (WIFEXITED(status)) return QStringLiteral("exit %1").arg(WEXITSTATUS(status));
        if (WIFSIGNALED(status)) return QStringLiteral("signal %1").arg(WTERMSIG(status));
        return QStringLiteral("status %1").arg(status);
    }

private:
    /** True when \a pid is gone (reaped now or already) within \a limitMs. */
    bool waitFor(pid_t pid, int limitMs)
    {
        for (int waited = 0;; waited += 10) {
            int status = 0;
            const pid_t done = m_waitPid(pid, &status, WNOHANG);
            if (done == pid) m_lastEnd = exitText(status);
            if (done != 0) return true;
            if (waited >= limitMs) return false;
            ::usleep(10 * 1000);
        }
    }

    void closeConnection()
    {
        if (m_fd >= 0) ::close(m_fd);
        m_fd = -1;
    }

    HelperSpawner m_spawner;
    Log m_log;
    HelperTimings m_timings;
    WaitPid m_waitPid;
    pid_t m_pid = 0;
    int m_fd = -1;
    QString m_lastEnd;
    std::vector<pid_t> m_abandoned;
};
}
