// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <fcntl.h>
#include <libproc.h>
#include <pthread.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <QByteArray>
#include <QtGlobal>

namespace KRdp::Platform
{
inline void secureZero(void *data, size_t size)
{
    ::memset(data, 0, size);
    __asm__ __volatile__("" : : "r"(data) : "memory");
}
inline std::optional<uint32_t> peerUserId(int socket)
{
    uid_t uid = 0;
    gid_t gid = 0;
    if (::getpeereid(socket, &uid, &gid) != 0) return std::nullopt;
    return uint32_t(uid);
}
/** An AF_UNIX stream socket, non-blocking and close-on-exec, or -1. */
inline int listenerSocket()
{
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (::fcntl(fd, F_SETFD, FD_CLOEXEC) != 0 || ::fcntl(fd, F_SETFL, O_NONBLOCK) != 0) { ::close(fd); return -1; }
    return fd;
}
/**
 * Binds \a listener to \a name inside the directory held by \a directoryFd, whatever has happened to the
 * directory's path since it was opened. macOS has no bindat() and no per-descriptor path, so a short-lived
 * child changes into the descriptor and binds the relative name. Only async-signal-safe calls run in the
 * child. Returns 0 or an errno value.
 */
inline int bindInDirectory(int listener, int directoryFd, const QByteArray &name)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (name.isEmpty() || name.contains('/') || name.size() >= qsizetype(sizeof(address.sun_path))) return ENAMETOOLONG;
    ::memcpy(address.sun_path, name.constData(), size_t(name.size()) + 1);
    const pid_t child = ::fork();
    if (child < 0) return errno;
    if (child == 0) {
        if (::fchdir(directoryFd) != 0) ::_exit(errno);
        if (::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) ::_exit(errno);
        ::_exit(0);
    }
    int status = 0;
    while (::waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) return errno;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : EIO;
}
/** True when two stats of one file show the same modification and status-change times. */
inline bool sameFileTimes(const struct stat &a, const struct stat &b)
{
    return a.st_mtimespec.tv_sec == b.st_mtimespec.tv_sec && a.st_mtimespec.tv_nsec == b.st_mtimespec.tv_nsec && a.st_ctimespec.tv_sec == b.st_ctimespec.tv_sec && a.st_ctimespec.tv_nsec == b.st_ctimespec.tv_nsec;
}

inline int stallBacktraceSignal() { return SIGUSR2; }
inline const char *stallBacktraceSignalName() { return "SIGUSR2"; }
inline void nameCurrentThread(const char *name) { ::pthread_setname_np(name); }

/**
 * Whether the channel manager may open drdynvc by itself while it is serviced. The seam of Task 1: macOS
 * lets the caller decide, by asking whether the client has joined drdynvc. Linux always answers true.
 */
template<typename J>
inline bool autoOpenDynamicChannel(J &&joined)
{
    return joined();
}

/** Open file descriptors of this process; needs no descriptor itself, so it works at EMFILE. */
class DescriptorCounter
{
public:
    /** -1 when unknown. */
    int count() const
    {
        const int needed = ::proc_pidinfo(::getpid(), PROC_PIDLISTFDS, 0, nullptr, 0);
        if (needed <= 0) return -1;
        QByteArray buffer(needed, Qt::Uninitialized);
        const int written = ::proc_pidinfo(::getpid(), PROC_PIDLISTFDS, 0, buffer.data(), needed);
        return written <= 0 ? -1 : int(written / PROC_PIDLISTFD_SIZE);
    }
};
}
