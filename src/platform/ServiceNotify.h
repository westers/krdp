// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <chrono>

namespace KRdp::Platform
{
/** The service manager's watchdog period for this process, or zero when none is armed. */
std::chrono::microseconds serviceWatchdogPeriod();
/** One keep-alive to the service manager. False when it could not be sent. */
bool serviceWatchdogPing();
}
