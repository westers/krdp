// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once
#include <cstdint>
namespace KRdp::Platform
{
/** The X11 keysym of \a character (what the wire carries on every platform), or 0 when it has none. */
inline uint32_t keysymForCharacter(char32_t character)
{
    switch (character) {
    case 0x08: return 0xff08;
    case 0x09: return 0xff09;
    case 0x0a:
    case 0x0d: return 0xff0d;
    case 0x1b: return 0xff1b;
    case 0x7f: return 0xffff;
    default: break;
    }
    if (character < 0x20 || (character > 0x7e && character < 0xa0) || (character >= 0xd800 && character <= 0xdfff) || character > 0x10ffff) return 0;
    if (character <= 0xff) return uint32_t(character);
    return 0x01000000u | uint32_t(character);
}
}
