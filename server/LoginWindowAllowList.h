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
#include <cstring>
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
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
    QList<int> rejectedLines; ///< their 1-based line numbers (never their content)
};

inline Parsed parse(const QByteArray &text)
{
    Parsed result;
    int number = 0;
    for (const QByteArray &raw : text.split('\n')) {
        ++number;
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
        if (validAccountName(line)) result.names.append(line);
        else {
            ++result.rejected;
            result.rejectedLines.append(number);
        }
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

enum class FileProblem {
    None,
    Missing,
    NotRegular,
    NotOwnedByRoot,
    WritableByOthers,
    TooLarge,
    Unreadable,
    HardLinked,
    ParentNotAFolder,
    ParentNotOwnedByRoot,
    ParentWritableByOthers,
    ParentUnreadable
};

inline FileProblem checkFile(mode_t mode, uid_t owner, off_t size, uid_t requiredOwner, nlink_t links = 1)
{
    if (!S_ISREG(mode)) return FileProblem::NotRegular;
    if (owner != requiredOwner) return FileProblem::NotOwnedByRoot;
    if (mode & (S_IWGRP | S_IWOTH)) return FileProblem::WritableByOthers;
    if (links != 1) return FileProblem::HardLinked;
    if (size > MaxFileSize) return FileProblem::TooLarge;
    return FileProblem::None;
}

/** The folder that holds the file: a real folder, owned by \a requiredOwner, not writable by group or others. */
inline FileProblem checkParent(mode_t mode, uid_t owner, uid_t requiredOwner)
{
    if (!S_ISDIR(mode)) return FileProblem::ParentNotAFolder;
    if (owner != requiredOwner) return FileProblem::ParentNotOwnedByRoot;
    if (mode & (S_IWGRP | S_IWOTH)) return FileProblem::ParentWritableByOthers;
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
    case FileProblem::HardLinked: return QStringLiteral("it has more than one hard link");
    case FileProblem::ParentNotAFolder: return QStringLiteral("its folder is not a plain folder (a link or a file)");
    case FileProblem::ParentNotOwnedByRoot: return QStringLiteral("its folder is not owned by root");
    case FileProblem::ParentWritableByOthers: return QStringLiteral("other accounts can write to its folder");
    case FileProblem::ParentUnreadable: return QStringLiteral("its folder cannot be opened");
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

/** Milliseconds from a steady source; a test seam for the cache. */
using Clock = std::function<qint64()>;

inline Clock steadyClock()
{
    return [] {
        return qint64(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    };
}

/**
 * The allow-list file, checked and read through one descriptor opened without following links; read again only when it changed.
 * The resolved uid set is cached for CacheMs: the broker asks on every input event, and a file open plus a directory lookup
 * on each would block its event loop. A removed account stays admitted for at most that long.
 */
class Source
{
public:
    static constexpr qint64 CacheMs = 1000;

    Source(QString path, UidLookup lookup, uid_t requiredOwner = 0, Clock clock = steadyClock())
        : m_path(std::move(path))
        , m_lookup(std::move(lookup))
        , m_owner(requiredOwner)
        , m_clock(std::move(clock))
    {
    }

    QSet<quint32> uids()
    {
        const qint64 now = m_clock();
        if (m_haveCache && now - m_cachedAt >= 0 && now - m_cachedAt < CacheMs) return m_cache;
        refresh();
        // Names are resolved again after the cache expires: an account can be deleted, created or its uid reused without the file changing.
        m_cache = m_problem == FileProblem::None ? resolve(m_names, m_lookup) : QSet<quint32>{};
        m_cachedAt = now;
        m_haveCache = true;
        report(m_cache);
        return m_cache;
    }
    FileProblem problem() const { return m_problem; }

private:
    static FileProblem openFailure(int error)
    {
        return error == ENOENT ? FileProblem::Missing : (error == ELOOP ? FileProblem::NotRegular : FileProblem::Unreadable);
    }

    /** Checks the folder that holds the file through its own descriptor, never following a link. */
    FileProblem checkFolder() const
    {
        const QByteArray encoded = QFile::encodeName(m_path);
        const char *path = encoded.constData();
        const char *slash = ::strrchr(path, '/');
        const QByteArray folder = !slash ? QByteArray(".") : (slash == path ? QByteArray("/") : QByteArray(path, qsizetype(slash - path)));
        const int fd = ::open(folder.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) return (errno == ELOOP || errno == ENOTDIR) ? FileProblem::ParentNotAFolder : FileProblem::ParentUnreadable;
        struct stat info{};
        const bool ok = ::fstat(fd, &info) == 0;
        ::close(fd);
        return ok ? checkParent(info.st_mode, info.st_uid, m_owner) : FileProblem::ParentUnreadable;
    }

    void refresh()
    {
        const QByteArray encoded = QFile::encodeName(m_path);
        // O_NONBLOCK: a FIFO put in place of the file must not block the root broker inside open().
        const int fd = ::open(encoded.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            settle(openFailure(errno), {});
            return;
        }
        struct stat info{};
        if (::fstat(fd, &info) != 0) {
            ::close(fd);
            settle(FileProblem::Unreadable, {});
            return;
        }
        FileProblem found = checkFile(info.st_mode, info.st_uid, info.st_size, m_owner, info.st_nlink);
        if (found == FileProblem::None) found = checkFolder();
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
        if (found != FileProblem::None) {
            settle(found, {});
            return;
        }
        const Parsed parsed = parse(text);
        settle(found, parsed.names);
        if (parsed.rejected > 0) {
            QStringList numbers;
            for (const int number : parsed.rejectedLines) numbers.append(QString::number(number));
            qWarning().noquote() << "Login window allow-list" << m_path << ":" << parsed.rejected << "line(s) not understood and ignored, line number(s)"
                                 << numbers.join(QLatin1Char(','));
        }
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
    Clock m_clock;
    Stamp m_stamp;
    bool m_haveStamp = false;
    FileProblem m_problem = FileProblem::Missing;
    QStringList m_names;
    QSet<quint32> m_cache;
    qint64 m_cachedAt = 0;
    bool m_haveCache = false;
    std::optional<FileProblem> m_reported;
    int m_reportedCount = -1;
};
}
