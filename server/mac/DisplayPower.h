// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <optional>

namespace KRdp
{
/**
 * What the worker asks of the Mac's power management (Ruling R2 of plan 3). One hold at a time; every call is safe to
 * repeat. The real one is MacDisplayPower (IOKit assertions); tests use a fake.
 */
class DisplayPower
{
public:
    virtual ~DisplayPower() = default;
    /** Wakes a sleeping display: the "someone is at the Mac" signal. False when macOS refused. */
    virtual bool wake() = 0;
    /** Keeps the display and the system awake until releaseAwake(). Asking again while held does nothing. False when refused. */
    virtual bool holdAwake() = 0;
    /** Drops the hold. Safe when nothing is held. */
    virtual void releaseAwake() = 0;
    /** Whether the main display is asleep now; none when that cannot be told. */
    virtual std::optional<bool> displayAsleep() const = 0;
};
}
