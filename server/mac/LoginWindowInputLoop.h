// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The login-window input helper's loop as a template over a port: pure POSIX, no Apple header, so Hal and the Mac both test it.
#pragma once

#include <QString>

#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <functional>

#include "LoginWindowInputProtocol.h"

namespace KRdp::LoginWindowInput
{
inline constexpr quint32 NotPrivileged = 0xe00002c1; ///< kIOReturnNotPrivileged: the console uid is not ours (any more)

/**
 * The helper's start-up, before it becomes the console uid: the login window must still be on the console right now (the console can move
 * between the parent's read and this process's start). When it is not, nothing is dropped and the helper leaves with ExitConsoleChanged.
 * \a console: bool(), a fresh read. \a drop: the privilege drop, int(), 0 = go on. \a log gets one line.
 */
template <class Console, class Drop, class Log>
int helperPrologue(Console &&console, Drop &&drop, Log &&log)
{
    if (!console()) {
        log(QStringLiteral("the login window is no longer on the console; not dropping privileges"));
        return ExitConsoleChanged;
    }
    return drop();
}

inline qint64 steadyNowMs()
{
    return qint64(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

/** The helper's "ready": written once, after the console wait, the privilege drop and the HID open, before the first frame is read. */
inline bool sendReady(int fd)
{
    const quint8 byte = ReadyByte;
    return ::write(fd, &byte, 1) == 1;
}

/** Reads exactly \a size bytes; false at the end of the stream, on an error, or when \a stop became set during an interrupted read. */
inline bool readFully(int fd, char *buffer, int size, const volatile sig_atomic_t &stop)
{
    int have = 0;
    while (have < size) {
        if (stop) return false;
        const ssize_t got = ::read(fd, buffer + have, size_t(size - have));
        if (got > 0) {
            have += int(got);
        } else if (got == 0 || errno != EINTR) {
            return false;
        }
    }
    return true;
}

/**
 * A port that asks "is the login window still on the console?" before every post (defence in depth: the parent checks too). When it is not,
 * nothing is posted, the answer is NotPrivileged (so the loop ends the helper) and \a what says "console". This covers releases as well:
 * a key-up is never posted into a user's session.
 */
template <class Port, class Console>
struct ConsoleGuardedPort
{
    Port &port;
    Console console; ///< bool(): true while the login window is on the console, read now
    quint32 post(const Message &message, const char **what)
    {
        if (!console()) {
            *what = "console";
            return NotPrivileged;
        }
        return port.post(message, what);
    }
};

/** Posts what \a held says is down as releases, then forgets it. A refused release is logged by kind and code only. */
template <class Port, class Log>
void releaseHeld(Port &port, HeldInput &held, Log &log)
{
    for (const Message &release : held.releases()) {
        const char *what = "";
        const quint32 rc = port.post(release, &what);
        if (rc != 0) log(QStringLiteral("a release was refused (%1, 0x%2)").arg(QLatin1String(what)).arg(rc, 8, 16, QLatin1Char('0')));
        if (rc == NotPrivileged) break; // the console is not ours: the rest would be refused too and must not go anywhere else
    }
    held.clear();
}

/**
 * The helper's whole life after it has the port: read a frame, post it, answer. Returns the helper's exit code.
 * \a Port: `quint32 post(const Message &, const char **what)`. \a log: `void(const QString &)`; it gets event kinds and return codes only.
 */
template <class Port, class Log>
int runHelperLoop(int fd, Port &port, Log &&log, const volatile sig_atomic_t &stop, const std::function<qint64()> &nowMs = steadyNowMs)
{
    HeldInput held;
    CountedThrottle refusedLog(LogIntervalMs); // a persistent refusal must not log once per keystroke
    for (;;) {
        char buffer[FrameSize];
        if (!readFully(fd, buffer, FrameSize, stop)) {
            releaseHeld(port, held, log);
            return ExitParentGone;
        }
        const auto message = decode(QByteArray(buffer, FrameSize));
        if (!message) {
            log(QStringLiteral("a frame did not decode; leaving"));
            releaseHeld(port, held, log);
            return ExitUsage;
        }
        const char *what = "";
        const quint32 rc = port.post(*message, &what);
        if (rc == 0) {
            held.note(*message); // only a post the kernel accepted can be down
            const quint8 answer = AckByte;
            if (::write(fd, &answer, 1) != 1) {
                releaseHeld(port, held, log);
                return ExitParentGone;
            }
            continue;
        }
        const quint8 answer = NackByte;
        [[maybe_unused]] const ssize_t written = ::write(fd, &answer, 1);
        if (rc == NotPrivileged) { // nothing is released: the new console owner's session is not ours to touch
            log(QStringLiteral("a post (%1) returned 0x%2").arg(QLatin1String(what)).arg(rc, 8, 16, QLatin1Char('0')));
            return ExitConsoleChanged;
        }
        if (const int count = refusedLog.note(nowMs())) {
            log(QStringLiteral("a post (%1) returned 0x%2 (%3 refused since the last line)").arg(QLatin1String(what)).arg(rc, 8, 16, QLatin1Char('0')).arg(count));
        }
    }
}
}
