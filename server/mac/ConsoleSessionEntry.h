// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// One IOConsoleUsers entry and how the console session is picked from them. Pure logic: no IOKit.
#pragma once

#include <QtGlobal>

#include <optional>
#include <vector>

namespace KRdp
{
/** One IOConsoleUsers entry, reduced to what the login-window input path needs. */
struct ConsoleSessionEntry
{
    bool onConsole = false;
    std::optional<qint64> uid; ///< empty when the key is missing or not an integer number
    std::optional<qint64> gid;
    std::optional<bool> loginDone; ///< empty when the key is missing or not a boolean
};

/** The first entry that is on the console, or nothing. */
inline std::optional<ConsoleSessionEntry> selectConsoleSession(const std::vector<ConsoleSessionEntry> &entries)
{
    for (const ConsoleSessionEntry &entry : entries) {
        if (entry.onConsole) return entry;
    }
    return std::nullopt;
}

/** The name of the first of uid/gid that is missing or outside 0..65535, or nullptr when both are usable ids. */
inline const char *consoleSessionIdProblem(const ConsoleSessionEntry &entry)
{
    const auto usable = [](const std::optional<qint64> &id) { return id && *id >= 0 && *id <= 65535; };
    if (!usable(entry.uid)) return "kCGSSessionUserIDKey";
    if (!usable(entry.gid)) return "kCGSSessionGroupIDKey";
    return nullptr;
}
}
