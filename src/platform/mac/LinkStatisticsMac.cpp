// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../LinkStatistics.h"
#include "LinkStatisticsMac.h"

#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>

namespace KRdp::Platform
{
qint64 socketQueuedBytes(qintptr socket)
{
    int queued = 0;
    socklen_t length = sizeof(queued);
    if (socket < 0 || ::getsockopt(int(socket), SOL_SOCKET, SO_NWRITE, &queued, &length) != 0) {
        return -1;
    }
    return queued;
}

std::optional<TcpInfo> tcpInfo(qintptr socket)
{
    tcp_connection_info raw{};
    socklen_t length = sizeof(raw);
    if (socket < 0 || ::getsockopt(int(socket), IPPROTO_TCP, TCP_CONNECTION_INFO, &raw, &length) != 0) {
        return std::nullopt;
    }
    TcpInfo info;
    // Milliseconds here; a round trip below the resolution reads 0 = unknown (no invented value).
    info.rttUs = smoothedRttUs(raw.tcpi_srtt);
    info.rttVarUs = qint64(raw.tcpi_rttvar) * 1000;
    info.totalRetransmits = raw.tcpi_txretransmitpackets;
    return info; // no delivery rate, minimum RTT or busy times on macOS
}
}
