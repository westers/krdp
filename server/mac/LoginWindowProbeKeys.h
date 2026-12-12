// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
// Pure logic of the type probe (no CoreGraphics, no IOKit): the variant names.
#pragma once

#include <QString>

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
    uint uid = 0;
    uint gid = 0;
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
}
