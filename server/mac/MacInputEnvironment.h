// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "InputEnvironment.h"

namespace KRdp
{
/**
 * The lock decision from what CGSessionCopyCurrentDictionary returned. No dictionary at all means the state is unknown and
 * counts as locked (fail safe: the lock-screen typing policy applies). A dictionary without the key is the normal unlocked
 * case (macOS adds CGSSessionScreenIsLocked only while the screen is locked); with the key, its value decides.
 */
inline bool lockedFromSessionValue(bool dictionaryPresent, bool keyPresent, bool keyValue)
{
    if (!dictionaryPresent) return true;
    return keyPresent && keyValue;
}

/**
 * The real environment: session lock state, current keyboard layout and secure-input state of this Mac. Main thread only.
 * \a passwordEntry (the login window): the context always reports locked, so the non-U.S. layout refusal and the no-Unicode-text rule
 * apply as on the lock screen.
 */
std::shared_ptr<const InputEnvironment> makeMacInputEnvironment(bool passwordEntry = false);
}
