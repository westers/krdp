// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../ServiceNotify.h"

#ifdef KRDP_HAVE_SYSTEMD
#include <systemd/sd-daemon.h>
#endif

#include <cstdint>

namespace KRdp::Platform
{
std::chrono::microseconds serviceWatchdogPeriod()
{
#ifdef KRDP_HAVE_SYSTEMD
    uint64_t usec = 0;
    // 0: keep the variables, so later checks and child processes still see them.
    if (sd_watchdog_enabled(0, &usec) > 0 && usec > 0) {
        return std::chrono::microseconds(static_cast<std::chrono::microseconds::rep>(usec));
    }
#endif
    return std::chrono::microseconds::zero();
}

bool serviceWatchdogPing()
{
#ifdef KRDP_HAVE_SYSTEMD
    return sd_notify(0, "WATCHDOG=1") > 0;
#else
    return false;
#endif
}
}
