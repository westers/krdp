// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <cstdint>

/** Evdev numbers are the neutral form of keys and buttons on every platform. */
namespace KRdp::Evdev
{
inline constexpr uint32_t KeyCapsLock = 58;
inline constexpr uint32_t KeyNumLock = 69;
inline constexpr uint32_t KeyScrollLock = 70;
inline constexpr int ButtonLeft = 0x110;
inline constexpr int ButtonRight = 0x111;
inline constexpr int ButtonMiddle = 0x112;
inline constexpr int ButtonSide = 0x113;
inline constexpr int ButtonExtra = 0x114;
}
