// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "InputPlanner.h"

namespace KRdp
{
/** Posts one planned event to the machine. The real one is CGEventPoster.mm; tests use a recorder and never post. */
class EventPoster
{
public:
    virtual ~EventPoster() = default;
    /** Posts \a event, then waits event.pauseAfterMs milliseconds (typed-character taps need real time between their events). */
    virtual void post(const PlannedEvent &event) = 0;
};
}
