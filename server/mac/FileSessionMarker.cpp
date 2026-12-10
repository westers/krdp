// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "FileSessionMarker.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace KRdp
{
namespace
{
constexpr qint64 MaxFileBytes = 512;
constexpr qsizetype MaxIdentityBytes = 256;

const QByteArray &magic()
{
    static const QByteArray line = QByteArrayLiteral("farside-session-v1\n");
    return line;
}

bool writeAll(int descriptor, const QByteArray &bytes)
{
    qsizetype done = 0;
    while (done < bytes.size()) {
        const ssize_t wrote = ::write(descriptor, bytes.constData() + done, size_t(bytes.size() - done));
        if (wrote <= 0) return false;
        done += qsizetype(wrote);
    }
    return true;
}
}

FileSessionMarker::FileSessionMarker(QString path)
    : m_path(std::move(path))
{
}

std::optional<QByteArray> FileSessionMarker::read() const
{
    const QByteArray path = QFile::encodeName(m_path);
    const int descriptor = ::open(path.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC); // a symlink fails here (ELOOP)
    if (descriptor < 0) return std::nullopt;
    struct stat info{};
    QByteArray content;
    bool ok = ::fstat(descriptor, &info) == 0 && S_ISREG(info.st_mode) && info.st_uid == ::geteuid() && (info.st_mode & 077) == 0
        && info.st_size <= MaxFileBytes;
    if (ok) {
        content.resize(qsizetype(info.st_size));
        qsizetype done = 0;
        while (ok && done < content.size()) {
            const ssize_t got = ::read(descriptor, content.data() + done, size_t(content.size() - done));
            if (got <= 0) ok = false;
            else done += qsizetype(got);
        }
    }
    ::close(descriptor);
    if (!ok || !content.startsWith(magic())) return std::nullopt;
    return content.mid(magic().size());
}

bool FileSessionMarker::write(const QByteArray &identity)
{
    if (identity.size() > MaxIdentityBytes) return false;
    const QString folder = QFileInfo(m_path).absolutePath();
    if (!QFileInfo::exists(folder)) {
        if (!QDir().mkpath(folder)) return false;
        ::chmod(QFile::encodeName(folder).constData(), 0700);
    }
    const QByteArray target = QFile::encodeName(m_path);
    const QByteArray temporary = target + ".tmp";
    ::unlink(temporary.constData());
    const int descriptor = ::open(temporary.constData(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (descriptor < 0) return false;
    bool ok = writeAll(descriptor, magic() + identity) && ::fsync(descriptor) == 0;
    ok = (::close(descriptor) == 0) && ok;
    if (ok) ok = ::rename(temporary.constData(), target.constData()) == 0; // replaces a symlink at the target, never follows it
    if (!ok) ::unlink(temporary.constData());
    return ok;
}

void FileSessionMarker::clear()
{
    ::unlink(QFile::encodeName(m_path).constData());
}
}
