// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

// Header-only: used by headers that tests and static libraries compile on their own.

#include <QByteArray>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <string.h>
#include <sys/socket.h>

namespace KRdp::Platform
{
inline void secureZero(void *data, size_t size)
{
    ::explicit_bzero(data, size);
}

/** The user id of the process at the other end of a local socket; nullopt when it cannot be read. */
inline std::optional<uint32_t> peerUserId(int socket)
{
    ucred credentials{};
    socklen_t length = sizeof(credentials);
    if (::getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0 || length != sizeof(credentials)) {
        return std::nullopt;
    }
    return uint32_t(credentials.uid);
}

/** A non-blocking, close-on-exec local stream socket, or -1. */
inline int listenerSocket()
{
    return ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
}

/** A bindable path to \a name inside the directory held open as \a directoryFd. */
inline QByteArray pathInDirectory(int directoryFd, const QByteArray &name)
{
    return "/proc/self/fd/" + QByteArray::number(directoryFd) + "/" + name;
}

/** The signal that makes a blocked main thread print its backtrace. */
inline int stallBacktraceSignal()
{
    return SIGRTMIN + 5;
}
}
