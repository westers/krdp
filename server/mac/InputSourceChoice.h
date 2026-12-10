// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QLatin1StringView>
#include <QString>

#include <optional>

namespace KRdp
{
/**
 * Whether a worker started with --source <name> posts real input to this Mac. Only real capture does: a test-pattern
 * (or any other, or unknown) worker never moves this Mac's pointer or types into it (Ruling R2 of plan 2b-ii).
 */
inline bool usesRealInput(const QString &sourceName)
{
    return sourceName == QLatin1String("capture");
}

/** Whether the worker may wake, hold awake and lock this Mac (SessionGuard): only the worker with the real screen; a test-pattern worker never does. */
inline bool guardsRealScreen(const QString &sourceName)
{
    return usesRealInput(sourceName);
}

/** The value of --lock-on-disconnect: true for "on", false for "off", nothing for anything else (the worker then exits 2). */
inline std::optional<bool> parseLockOnDisconnect(const QString &value)
{
    if (value == QLatin1String("on")) return true;
    if (value == QLatin1String("off")) return false;
    return std::nullopt;
}
}
