// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include "SystemdNotify.h"

#include "platform/ServiceNotify.h"

#include <algorithm>

namespace KRdp
{

SystemdNotify::SystemdNotify(QObject *parent)
    : QObject(parent)
{
    m_timer.setTimerType(Qt::CoarseTimer);
}

std::chrono::microseconds SystemdNotify::watchdogPeriod()
{
    return Platform::serviceWatchdogPeriod();
}

std::chrono::milliseconds SystemdNotify::pingInterval(std::chrono::microseconds period)
{
    using namespace std::chrono_literals;
    const auto third = std::chrono::duration_cast<std::chrono::milliseconds>(period / 3);
    return std::clamp(third, 1ms, 10000ms);
}

bool SystemdNotify::ping()
{
    if (watchdogPeriod() == std::chrono::microseconds::zero()) {
        return false;
    }
    return Platform::serviceWatchdogPing();
}

bool SystemdNotify::start()
{
    const auto period = watchdogPeriod();
    if (period == std::chrono::microseconds::zero()) {
        return false;
    }
    ping();
    m_timer.setInterval(pingInterval(period));
    connect(&m_timer, &QTimer::timeout, this, [] {
        SystemdNotify::ping();
    });
    m_timer.start();
    return true;
}

}
