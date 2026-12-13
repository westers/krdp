// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QtGlobal>

#include <optional>

#include "FrameSource.h"

namespace KRdp
{
/** What the login-window worker does with a picture before its first one has gone out. */
enum class SettleDecision {
    Send, ///< the size has held long enough (or no settling is asked for): encode and send
    Wait, ///< the same size, not long enough yet: drop this picture
    Restart, ///< the first picture, or the size changed: drop it and start the wait again
};

/**
 * The first-picture settle rule (R8-2: a fresh login window reports 960x540 for about 2 s, then 1920x1080). \a previous is the
 * geometry of the last picture seen, \a heldMs how long it has been unchanged. \a settleMs of 0 or less turns the rule off.
 */
inline SettleDecision settleDecision(const std::optional<FrameSource::Geometry> &previous, const FrameSource::Geometry &now, qint64 heldMs, int settleMs)
{
    if (settleMs <= 0) return SettleDecision::Send;
    if (!previous || *previous != now) return SettleDecision::Restart;
    return heldMs >= settleMs ? SettleDecision::Send : SettleDecision::Wait;
}
}
