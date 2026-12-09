// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "krdp_export.h"

#include <QtGlobal>

#include <optional>

namespace KRdp
{
/** What the kernel says about a connection's TCP socket. */
struct TcpInfo {
    qint64 rttUs = 0; ///< smoothed round-trip time; 0 = unknown
    qint64 rttVarUs = 0; ///< its mean deviation (jitter)
    quint64 totalRetransmits = 0; ///< segments retransmitted since the connection opened
    /// AUD-FIX12: the kernel's latest delivery-rate sample (tcpi_delivery_rate, bytes/s; 0 = none)
    quint64 deliveryRateBytesPerSecond = 0;
    /// ...and whether it was application-limited (tcpi_delivery_rate_app_limited): the sender
    /// had less to send than the path could take, so the rate says nothing about the path.
    bool deliveryRateAppLimited = true;
    /// AUD-FIX13 (LinkEvidence): the kernel's windowed minimum RTT (tcpi_min_rtt, us; 0 = unknown)
    qint64 minRttUs = 0;
    /// ...time busy sending and time limited by the peer's receive window (running totals, us);
    /// absent on a kernel without them
    std::optional<quint64> busyUs;
    std::optional<quint64> rwndLimitedUs;
};

namespace Platform
{
// Both are callable from any thread. An invalid socket or a failed query gives "unknown"
// (-1 / nullopt), never zeros.
/** Bytes still held for the socket (unsent plus unacknowledged), or -1 when unknown. */
KRDP_EXPORT qint64 socketQueuedBytes(qintptr socket);
KRDP_EXPORT std::optional<TcpInfo> tcpInfo(qintptr socket);
}
}
