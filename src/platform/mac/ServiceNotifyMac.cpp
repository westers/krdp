// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../ServiceNotify.h"

namespace KRdp::Platform
{
// launchd has no watchdog protocol; it restarts a process that exits.
std::chrono::microseconds serviceWatchdogPeriod()
{
    return std::chrono::microseconds::zero();
}

bool serviceWatchdogPing()
{
    return false;
}
}
