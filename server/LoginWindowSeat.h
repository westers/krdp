// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

namespace KRdp::LoginWindowSeat
{
/** The session id of the macOS login window. The broker's Target, the seat list and the worker's Hello agree on it. */
inline QString sessionId()
{
    return QStringLiteral("console-loginwindow");
}
}
