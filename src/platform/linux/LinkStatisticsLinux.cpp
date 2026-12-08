// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "platform/LinkStatistics.h"

#include <sys/ioctl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <linux/sockios.h>

#include <cstddef>

namespace KRdp::Platform
{
qint64 socketQueuedBytes(qintptr socket)
{
    int queued = 0;
    if (socket < 0 || ::ioctl(int(socket), SIOCOUTQ, &queued) != 0) {
        return -1;
    }
    return queued;
}

std::optional<TcpInfo> tcpInfo(qintptr socket)
{
    if (socket < 0) {
        return std::nullopt;
    }
    tcp_info info{};
    socklen_t length = sizeof(info);
    if (::getsockopt(int(socket), IPPROTO_TCP, TCP_INFO, &info, &length) != 0 || length < offsetof(tcp_info, tcpi_total_retrans) + sizeof(info.tcpi_total_retrans)) {
        return std::nullopt;
    }
    TcpInfo result{qint64(info.tcpi_rtt), qint64(info.tcpi_rttvar), quint64(info.tcpi_total_retrans)};
    if (length >= offsetof(tcp_info, tcpi_delivery_rate) + sizeof(info.tcpi_delivery_rate)) {
        // glibc's tcp_info leaves out <linux/tcp.h>'s tcpi_delivery_rate_app_limited: bit 0 of the
        // byte after tcpi_snd_wscale/tcpi_rcv_wscale (the one before tcpi_rto).
        static_assert(offsetof(tcp_info, tcpi_rto) == 8, "tcp_info layout: the app-limited bit is byte 7");
        const auto *bytes = reinterpret_cast<const unsigned char *>(&info);
        result.deliveryRateBytesPerSecond = quint64(info.tcpi_delivery_rate);
        result.deliveryRateAppLimited = (bytes[offsetof(tcp_info, tcpi_rto) - 1] & 0x1) != 0;
    }
    if (length >= offsetof(tcp_info, tcpi_min_rtt) + sizeof(info.tcpi_min_rtt)) {
        result.minRttUs = qint64(info.tcpi_min_rtt == ~0u ? 0 : info.tcpi_min_rtt);
    }
    if (length >= offsetof(tcp_info, tcpi_rwnd_limited) + sizeof(info.tcpi_rwnd_limited)) {
        result.busyUs = quint64(info.tcpi_busy_time);
        result.rwndLimitedUs = quint64(info.tcpi_rwnd_limited);
    }
    return result;
}
}
