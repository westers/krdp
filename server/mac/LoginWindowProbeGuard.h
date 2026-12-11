// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
#pragma once

#include <QString>

namespace KRdp
{
/** True only when nobody owns the console: name empty, or "loginwindow", and uid 0. Every probe that posts input asks this first. */
inline bool consoleIsLoginWindow(const QString &consoleUser, uint consoleUid)
{
    return consoleUid == 0 && (consoleUser.isEmpty() || consoleUser == QLatin1String("loginwindow"));
}

/**
 * The guard every posting probe uses: two independent signals must agree. The console user lookup can fail (it then reads as
 * "", 0, which looks like the login window), so /dev/console must also be owned by root (a signed-in user owns it) and
 * its stat must have worked.
 */
inline bool mayPostAtLoginWindow(const QString &consoleUser, uint consoleUid, bool consoleDeviceStatOk, uint consoleDeviceOwnerUid)
{
    return consoleIsLoginWindow(consoleUser, consoleUid) && consoleDeviceStatOk && consoleDeviceOwnerUid == 0;
}
}
