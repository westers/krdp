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
}
