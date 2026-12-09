// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

// Header-only: used by headers that tests and static libraries compile on their own.

#include <QByteArray>
#include <QtGlobal>

#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <dirent.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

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

/**
 * Binds \a listener to \a name inside the directory held by \a directoryFd, whatever has happened to the
 * directory's path since it was opened. Returns 0 or an errno value.
 */
inline int bindInDirectory(int listener, int directoryFd, const QByteArray &name)
{
    const QByteArray path = QByteArray("/proc/self/fd/") + QByteArray::number(directoryFd) + '/' + name;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (name.isEmpty() || name.contains('/') || path.size() >= qsizetype(sizeof(address.sun_path))) {
        return ENAMETOOLONG;
    }
    ::memcpy(address.sun_path, path.constData(), size_t(path.size()) + 1);
    return ::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0 ? 0 : errno;
}

/** True when two stats of one file show the same modification and status-change times. */
inline bool sameFileTimes(const struct stat &a, const struct stat &b)
{
    return a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec && a.st_ctim.tv_sec == b.st_ctim.tv_sec && a.st_ctim.tv_nsec == b.st_ctim.tv_nsec;
}

/** The signal that makes a blocked main thread print its backtrace. */
inline int stallBacktraceSignal()
{
    return SIGRTMIN + 5;
}

inline const char *stallBacktraceSignalName()
{
    return "SIGRTMIN+5";
}

inline void nameCurrentThread(const char *name)
{
    ::pthread_setname_np(::pthread_self(), name);
}

/**
 * Whether the channel manager may open drdynvc by itself while it is serviced. Linux always does, as FreeRDP's own
 * WTSVirtualChannelManagerCheckFileDescriptor() does. \a clientJoinedDrdynvc is not evaluated here.
 */
template<typename Joined>
inline bool autoOpenDynamicChannel(Joined &&clientJoinedDrdynvc)
{
    Q_UNUSED(clientJoinedDrdynvc)
    return true;
}

/** Open file descriptors of this process. */
class DescriptorCounter
{
public:
    DescriptorCounter()
        : m_directory(::opendir("/proc/self/fd")) // kept open: it cannot be opened at EMFILE
    {
    }
    ~DescriptorCounter()
    {
        if (m_directory) {
            ::closedir(m_directory);
        }
    }
    DescriptorCounter(const DescriptorCounter &) = delete;
    DescriptorCounter &operator=(const DescriptorCounter &) = delete;

    /** -1 when unknown. */
    int count() const
    {
        if (!m_directory) {
            return -1;
        }
        ::rewinddir(m_directory);
        int entries = 0;
        while (::readdir(m_directory)) {
            ++entries;
        }
        return entries - 3; // ".", ".." and the directory stream itself
    }

private:
    DIR *m_directory = nullptr;
};
}
