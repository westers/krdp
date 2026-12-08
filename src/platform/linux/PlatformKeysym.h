// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <cstdint>

#include <xkbcommon/xkbcommon.h>

namespace KRdp::Platform
{
/** The X keysym of a typed character (carried as nativeVirtualKey); 0 when it has none. */
inline uint32_t keysymForCharacter(char32_t character)
{
    return xkb_utf32_to_keysym(character);
}
}
