// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QTimer>

#include <memory>
#include <optional>

#include "DisplayPower.h"
#include "ScreenSession.h"
#include "SessionGuard.h"
#include "SessionMarker.h"

namespace KRdpFakes
{
/** Records what the guard asked of the power management; nothing here touches a real display. */
class FakePower final : public KRdp::DisplayPower
{
public:
    QStringList calls; ///< "wake", "hold", "release" in order
    bool asleep = false;
    bool refuseWake = false;
    bool refuseHold = false;
    bool held = false;
    bool wake() override
    {
        calls << QStringLiteral("wake");
        return !refuseWake;
    }
    bool holdAwake() override
    {
        calls << QStringLiteral("hold");
        if (refuseHold) return false;
        held = true;
        return true;
    }
    void releaseAwake() override
    {
        if (held) calls << QStringLiteral("release");
        held = false;
    }
    std::optional<bool> displayAsleep() const override { return asleep; }
};

/** A screen that shows "locked" a little after it was asked to, or never. */
class FakeSession final : public KRdp::ScreenSession
{
public:
    bool locked = false;
    bool neverLocks = false;
    bool accept = true; ///< what requestLock() answers
    int showsLockedAfterMs = 20;
    int requests = 0;
    QByteArray id = QByteArrayLiteral("boot=1 session=7");
    std::optional<bool> isLocked() const override { return locked; }
    bool requestLock() override
    {
        ++requests;
        if (!neverLocks) QTimer::singleShot(showsLockedAfterMs, &m_context, [this] { locked = true; });
        return accept;
    }
    QByteArray identity() const override { return id; }

private:
    QObject m_context; ///< a pending "shows locked" dies with the session
};

struct MarkerState {
    std::optional<QByteArray> content;
    int writes = 0;
    int clears = 0;
    bool refuseWrite = false;
};

class FakeMarker final : public KRdp::SessionMarker
{
public:
    explicit FakeMarker(std::shared_ptr<MarkerState> state)
        : m_state(std::move(state))
    {
    }
    std::optional<QByteArray> read() const override { return m_state->content; }
    bool write(const QByteArray &identity) override
    {
        ++m_state->writes;
        if (m_state->refuseWrite) return false;
        m_state->content = identity;
        return true;
    }
    void clear() override
    {
        ++m_state->clears;
        m_state->content.reset();
    }

private:
    std::shared_ptr<MarkerState> m_state;
};

/** Short waits so a whole test file runs in about two seconds; every negative wait covers several intervals. */
inline KRdp::SessionGuard::Options fast()
{
    KRdp::SessionGuard::Options options;
    options.lockDelayMs = 60;
    options.confirmPollMs = 10;
    options.confirmTimeoutMs = 150;
    options.attempts = 3;
    options.rewakeMs = 40;
    return options;
}
}
