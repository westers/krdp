// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QDebug>
#include <QFile>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cerrno>
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <functional>
#include <optional>

namespace KRdp::LoginWindowAllowList
{
inline constexpr char DefaultPath[] = "/Library/Application Support/Farside/login-window-users";
inline constexpr off_t MaxFileSize = 4096;

/** A macOS short name as this feature accepts it: letters, digits, underscore, dot and dash, not starting with a dash or dot, at most 31 characters. */
inline bool validAccountName(const QString &name)
{
    if (name.isEmpty() || name.size() > 31) return false;
    for (qsizetype i = 0; i < name.size(); ++i) {
        const char16_t c = name.at(i).unicode();
        const bool letter = (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z');
        const bool digit = c >= u'0' && c <= u'9';
        const bool first = letter || digit || c == u'_';
        if (i == 0 ? !first : !(first || c == u'.' || c == u'-')) return false;
    }
    return true;
}

struct Parsed {
    QStringList names;
    int rejected = 0; ///< lines that are not comments, not blank and not a valid name
};

inline Parsed parse(const QByteArray &text)
{
    Parsed result;
    for (const QByteArray &raw : text.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (validAccountName(line)) result.names.append(line);
        else ++result.rejected;
    }
    return result;
}

using UidLookup = std::function<std::optional<quint32>(const QString &)>;

/** The uids of \a names that exist and are not root. */
inline QSet<quint32> resolve(const QStringList &names, const UidLookup &lookup)
{
    QSet<quint32> uids;
    for (const QString &name : names) {
        const auto uid = lookup ? lookup(name) : std::nullopt;
        if (uid && *uid != 0) uids.insert(*uid);
    }
    return uids;
}

inline UidLookup systemLookup()
{
    return [](const QString &name) -> std::optional<quint32> {
        const QByteArray local = name.toLocal8Bit();
        const struct passwd *entry = ::getpwnam(local.constData());
        if (!entry) return std::nullopt;
        return quint32(entry->pw_uid);
    };
}

enum class FileProblem { None, Missing, NotRegular, NotOwnedByRoot, WritableByOthers, TooLarge, Unreadable };

inline FileProblem checkFile(mode_t mode, uid_t owner, off_t size, uid_t requiredOwner)
{
    if (!S_ISREG(mode)) return FileProblem::NotRegular;
    if (owner != requiredOwner) return FileProblem::NotOwnedByRoot;
    if (mode & (S_IWGRP | S_IWOTH)) return FileProblem::WritableByOthers;
    if (size > MaxFileSize) return FileProblem::TooLarge;
    return FileProblem::None;
}

inline QString describe(FileProblem problem)
{
    switch (problem) {
    case FileProblem::None: return QStringLiteral("ok");
    case FileProblem::Missing: return QStringLiteral("the file does not exist");
    case FileProblem::NotRegular: return QStringLiteral("it is not a plain file (a link or a folder)");
    case FileProblem::NotOwnedByRoot: return QStringLiteral("it is not owned by root");
    case FileProblem::WritableByOthers: return QStringLiteral("other accounts can write to it");
    case FileProblem::TooLarge: return QStringLiteral("it is larger than 4096 bytes");
    case FileProblem::Unreadable: return QStringLiteral("it cannot be read");
    }
    return {};
}

/** The modification time of \a info in nanoseconds; macOS and Linux name the field differently. */
inline qint64 mtimeNs(const struct stat &info)
{
#ifdef Q_OS_MACOS
    return qint64(info.st_mtimespec.tv_sec) * 1000000000 + info.st_mtimespec.tv_nsec;
#else
    return qint64(info.st_mtim.tv_sec) * 1000000000 + info.st_mtim.tv_nsec;
#endif
}

/** The allow-list file, checked and read through one descriptor opened without following links; read again only when it changed. */
class Source
{
public:
    Source(QString path, UidLookup lookup, uid_t requiredOwner = 0)
        : m_path(std::move(path))
        , m_lookup(std::move(lookup))
        , m_owner(requiredOwner)
    {
    }

    QSet<quint32> uids()
    {
        refresh();
        // Names are resolved on every call: an account can be deleted, created or its uid reused without the file changing.
        const QSet<quint32> uids = m_problem == FileProblem::None ? resolve(m_names, m_lookup) : QSet<quint32>{};
        report(uids);
        return uids;
    }
    FileProblem problem() const { return m_problem; }

private:
    void refresh()
    {
        const QByteArray encoded = QFile::encodeName(m_path);
        const int fd = ::open(encoded.constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            settle(errno == ENOENT ? FileProblem::Missing : (errno == ELOOP ? FileProblem::NotRegular : FileProblem::Unreadable), {});
            return;
        }
        struct stat info{};
        if (::fstat(fd, &info) != 0) {
            ::close(fd);
            settle(FileProblem::Unreadable, {});
            return;
        }
        const FileProblem found = checkFile(info.st_mode, info.st_uid, info.st_size, m_owner);
        const Stamp stamp{quint64(info.st_ino), qint64(info.st_size), mtimeNs(info)};
        if (found == FileProblem::None && m_haveStamp && stamp == m_stamp && m_problem == FileProblem::None) {
            ::close(fd);
            return; // unchanged
        }
        QByteArray text;
        if (found == FileProblem::None) {
            char buffer[512];
            ssize_t got = 0;
            while ((got = ::read(fd, buffer, sizeof buffer)) > 0) text.append(buffer, qsizetype(got));
        }
        ::close(fd);
        m_stamp = stamp;
        m_haveStamp = true;
        settle(found, found == FileProblem::None ? parse(text).names : QStringList{});
    }

    void settle(FileProblem problem, const QStringList &names)
    {
        m_problem = problem;
        m_names = names;
        if (problem != FileProblem::None) m_haveStamp = false;
    }

    /** Logs the first state and every change of problem or of the number of accounts; never the names. */
    void report(const QSet<quint32> &uids)
    {
        const int count = int(uids.size());
        if (m_reported && *m_reported == m_problem && m_reportedCount == count) return;
        m_reported = m_problem;
        m_reportedCount = count;
        if (m_problem != FileProblem::None) {
            qWarning().noquote() << "Login window allow-list" << m_path << "is not used:" << describe(m_problem) << "- nobody is admitted at the login window";
        } else {
            qInfo().noquote() << "Login window allow-list read:" << count << "account(s)";
        }
    }

    struct Stamp {
        quint64 inode = 0;
        qint64 size = 0;
        qint64 mtimeNs = 0;
        bool operator==(const Stamp &) const = default;
    };
    QString m_path;
    UidLookup m_lookup;
    uid_t m_owner;
    Stamp m_stamp;
    bool m_haveStamp = false;
    FileProblem m_problem = FileProblem::Missing;
    QStringList m_names;
    std::optional<FileProblem> m_reported;
    int m_reportedCount = -1;
};
}
