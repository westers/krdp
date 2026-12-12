// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B (every use is marked
// "lwprobe: removed in plan B"). One switch, read from the environment of the process: FARSIDE_LWPROBE_ALLOW_ROOT_WORKER=1.
// Only a LaunchDaemon plist written by root (scripts/mac/lw-probe.sh install-route) sets it. Without it every function here
// answers "no" and the callers behave exactly as before. On any platform but macOS it is always off.
#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include <functional>
#include <optional>

#ifdef Q_OS_MACOS
#include <pwd.h>
#endif

namespace KRdp::LwprobeRoute
{
inline constexpr char AllowVariable[] = "FARSIDE_LWPROBE_ALLOW_ROOT_WORKER";
inline constexpr char UserVariable[] = "FARSIDE_LWPROBE_USER";

/** The value that switches the route on: exactly "1". */
inline bool switchedOn(const QByteArray &value)
{
    return value == "1";
}

/** [a-z_][a-z0-9_-]* and at most 31 characters (a macOS short name): the only account names the route admits. */
inline bool validAccountName(const QString &name)
{
    if (name.isEmpty() || name.size() > 31) return false;
    for (qsizetype i = 0; i < name.size(); ++i) {
        const char16_t c = name.at(i).unicode();
        const bool lower = c >= u'a' && c <= u'z';
        const bool digit = c >= u'0' && c <= u'9';
        if (i == 0 ? !(lower || c == u'_') : !(lower || digit || c == u'_' || c == u'-')) return false;
    }
    return true;
}

/** lwprobe: removed in plan B. Is the route switched on in this process? Always false off macOS. */
inline bool enabled()
{
#ifdef Q_OS_MACOS
    return switchedOn(qgetenv(AllowVariable));
#else
    return false;
#endif
}

/** The uid the route admits as the RDP user: nothing unless \a on, the name is valid, and \a lookup finds a non-root uid for it. */
inline std::optional<quint32> admittedUid(bool on, const QString &name, const std::function<std::optional<quint32>(const QString &)> &lookup)
{
    if (!on || !validAccountName(name) || !lookup) return std::nullopt;
    const auto uid = lookup(name);
    if (!uid || *uid == 0) return std::nullopt;
    return uid;
}

/** lwprobe: removed in plan B. The uid of the account named in FARSIDE_LWPROBE_USER, when the route is on. */
inline std::optional<quint32> admittedUid()
{
#ifdef Q_OS_MACOS
    return admittedUid(enabled(), QString::fromLocal8Bit(qgetenv(UserVariable)), [](const QString &name) -> std::optional<quint32> {
        const QByteArray local = name.toLocal8Bit();
        const struct passwd *entry = ::getpwnam(local.constData());
        if (!entry) return std::nullopt;
        return quint32(entry->pw_uid);
    });
#else
    return std::nullopt;
#endif
}
}
