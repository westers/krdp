// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <optional>

namespace KRdp
{
/**
 * ScreenSession::isLocked() from what CGSessionCopyCurrentDictionary returned. An unreadable dictionary is unknown (none), so
 * the lock guard asks for a lock instead of believing one exists. This differs on purpose from lockedFromSessionValue() in
 * MacInputEnvironment.h, which treats it as locked for typing. A dictionary without the key is the unlocked case (macOS adds
 * CGSSessionScreenIsLocked only while locked); with the key, its value decides.
 */
inline std::optional<bool> lockStateFromSession(bool dictionaryPresent, bool keyPresent, bool keyValue)
{
    if (!dictionaryPresent) return std::nullopt;
    return keyPresent && keyValue;
}
}
