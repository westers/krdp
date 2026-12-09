// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "BrokerLink.h"

#include <QFile>

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "PlatformPrimitives.h"
#include "WorkerSocketBinding.h"

namespace KRdp::BrokerLink
{
namespace
{
int fail(QString *error, const QString &message, int fd = -1)
{
    if (fd >= 0) ::close(fd);
    if (error) *error = message;
    return -1;
}
}

int connectToBroker(const QString &directory, uid_t brokerUid, QString *error)
{
    const QByteArray path = QFile::encodeName(directory);
    const QByteArray socketPath = path + "/worker.sock";
    struct stat info{};
    if (::lstat(path.constData(), &info) != 0 || !WorkerSocketBinding::serviceDirectoryAcceptable(info, brokerUid)) {
        return fail(error, QStringLiteral("the broker's socket directory is missing or not the service's own"));
    }
    if (::lstat(socketPath.constData(), &info) != 0 || !S_ISSOCK(info.st_mode) || info.st_uid != brokerUid) {
        return fail(error, QStringLiteral("the broker's socket is not there"));
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socketPath.size() >= qsizetype(sizeof(address.sun_path))) return fail(error, QStringLiteral("socket path too long"));
    ::memcpy(address.sun_path, socketPath.constData(), size_t(socketPath.size()) + 1);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return fail(error, QStringLiteral("cannot create a socket"));
    ::fcntl(fd, F_SETFD, FD_CLOEXEC);
    if (::connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
        return fail(error, QStringLiteral("cannot connect: %1").arg(QString::fromLocal8Bit(std::strerror(errno))), fd);
    }
    const auto peer = Platform::peerUserId(fd);
    if (!peer || *peer != brokerUid) return fail(error, QStringLiteral("the listening process is not the broker"), fd);
    return fd;
}
}
