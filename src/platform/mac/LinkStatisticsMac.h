// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QtGlobal>

namespace KRdp::Platform
{
/**
 * The smoothed round trip in microseconds from macOS's tcpi_srtt, which counts whole milliseconds. A round trip below
 * that resolution reads 0: that is "unknown" (TcpInfo consumers treat rttUs <= 0 as no data), never an invented value.
 */
inline qint64 smoothedRttUs(quint32 srttMilliseconds)
{
    return qint64(srttMilliseconds) * 1000;
}
}
