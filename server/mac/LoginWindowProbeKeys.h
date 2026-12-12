// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
// Pure logic of the type probe (no CoreGraphics, no IOKit): the variant names.
#pragma once

#include <QString>
#include <QtGlobal>

#include <optional>
#include <vector>

namespace KRdp
{
/** The event paths `--lw-probe type` tries, one watched child each, in this order (the CoreGraphics control last). */
inline const char *const *loginWindowTypeVariants(int *count)
{
    static const char *const variants[] = {"iohid-console-uid", "iohid", "iohid-abs", "null"};
    *count = int(sizeof(variants) / sizeof(variants[0]));
    return variants;
}

inline bool isLoginWindowTypeVariant(const QString &name)
{
    int count = 0;
    const char *const *variants = loginWindowTypeVariants(&count);
    for (int i = 0; i < count; ++i) {
        if (name == QLatin1String(variants[i])) return true;
    }
    return false;
}

/** One IOConsoleUsers entry, reduced to what the iohid-console-uid variant needs. */
struct ConsoleSessionEntry
{
    bool onConsole = false;
    std::optional<qint64> uid; ///< empty when the key is missing or not an integer number
    std::optional<qint64> gid;
    bool loginDone = false;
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
