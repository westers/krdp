// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "SessionGuard.h"

#include <QDebug>

#include <algorithm>
#include <utility>

namespace KRdp
{
SessionGuard::SessionGuard(std::shared_ptr<DisplayPower> power, std::shared_ptr<ScreenSession> session, std::unique_ptr<SessionMarker> marker,
                           const Options &options, QObject *parent)
    : QObject(parent)
    , m_power(std::move(power))
    , m_session(std::move(session))
    , m_marker(std::move(marker))
    , m_options(options)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(m_options.lockDelayMs);
    connect(&m_delay, &QTimer::timeout, this, [this] { startLock(m_options.attempts, false, {}); });
    m_poll.setInterval(m_options.confirmPollMs);
    connect(&m_poll, &QTimer::timeout, this, &SessionGuard::pollLock);
    m_rewake.setInterval(m_options.rewakeMs);
    connect(&m_rewake, &QTimer::timeout, this, &SessionGuard::rewake);
}

SessionGuard::~SessionGuard()
{
    releaseHold(); // a hold never outlives the guard
}

void SessionGuard::setViewerPolicy(bool active, bool wakeEnabled, bool connected)
{
    connected = connected || active; // a viewer that is watching is connected
    if (connected) {
        m_delay.stop(); // back before the lock fell due: a blip, not a disconnect
        if (!m_viewerActive) {
            m_viewerActive = true; // from here on "a viewer is connected"
            openSession();
        }
        applyWake(active && wakeEnabled); // the hold follows what is watched, the lock follows who is connected
        return;
    }
    if (!m_viewerActive) return;
    m_viewerActive = false;
    m_rewake.stop();
    if (!m_options.lockOnDisconnect) {
        finishSession();
        return;
    }
    m_delay.start(); // the lock falls due after the delay; a hold taken while the viewer was watching stays until it is confirmed (none is held when it was not)
}

void SessionGuard::applyWake(bool enabled)
{
    m_wakeEnabled = enabled;
    if (!enabled) {
        releaseHold();
        m_rewake.stop();
        return;
    }
    if (!m_hold) {
        if (!m_power->wake()) qWarning() << "Display wake: macOS refused to wake the display";
        m_hold = m_power->holdAwake();
        if (m_hold) qInfo() << "Display wake: a viewer is connected, the display is woken and held awake";
        else qWarning() << "Display wake: macOS refused to keep the display awake";
    }
    m_rewakeLogged = false;
    if (!m_rewake.isActive()) m_rewake.start(); // restarting would starve the re-wake of a policy repeated often
}

void SessionGuard::rewake()
{
    if (!m_viewerActive || !m_wakeEnabled) return;
    if (!m_hold) m_hold = m_power->holdAwake(); // a refused hold is tried again
    if (m_power->displayAsleep().value_or(false)) {
        if (!std::exchange(m_rewakeLogged, true)) qInfo() << "Display wake: the display went to sleep during a session; waking it";
        m_power->wake();
    } else {
        m_rewakeLogged = false;
    }
}

void SessionGuard::openSession()
{
    if (m_sessionOpen) return;
    m_sessionOpen = true;
    if (!m_marker->write(m_session->identity())) {
        qWarning() << "Session marker: cannot record the open session; a worker that dies during it will not lock the Mac when it restarts";
    }
}

void SessionGuard::finishSession(bool clearMarker)
{
    releaseHold();
    m_rewake.stop();
    if (clearMarker) m_marker->clear();
    m_sessionOpen = false;
}

void SessionGuard::releaseHold()
{
    if (!std::exchange(m_hold, false)) return;
    m_power->releaseAwake();
    qInfo() << "Display wake: the hold is released";
}

void SessionGuard::ending(std::function<void()> done)
{
    m_delay.stop();
    m_rewake.stop();
    m_viewerActive = false;
    if (!m_sessionOpen && !m_locking) {
        releaseHold();
        if (done) done();
        return;
    }
    startLock(1, false, std::move(done)); // one bounded attempt: the broker waits 5 s for a worker that was told to stop
}

void SessionGuard::recoverFromCrash()
{
    const std::optional<QByteArray> marker = m_marker->read();
    if (!marker) return;
    const QByteArray now = m_session->identity();
    if (!marker->isEmpty() && !now.isEmpty() && *marker != now) {
        qInfo() << "Session marker: it is from an earlier boot or login; discarded";
        m_marker->clear();
        return;
    }
    if (m_options.lockOnDisconnect)
        qWarning() << "Session marker: the previous worker ended during a session; locking this Mac";
    else
        qWarning() << "Session marker: the previous worker ended during a session; locking is off, the marker is discarded";
    m_sessionOpen = true;
    startLock(m_options.attempts, true, {});
}

void SessionGuard::startLock(int attempts, bool clearMarkerAlways, std::function<void()> done)
{
    const bool someoneWaits = static_cast<bool>(done);
    if (done) m_waiters.push_back(std::move(done));
    m_clearMarkerAlways = m_clearMarkerAlways || clearMarkerAlways;
    m_delay.stop();
    if (m_locking) { // one lock at a time; its answer reaches every waiter
        if (someoneWaits) m_attemptsLeft = std::min(m_attemptsLeft, attempts - 1); // a worker that ends waits for the attempt in progress only (R8)
        return;
    }
    if (!m_options.lockOnDisconnect) {
        finishSession();
        runWaiters();
        return;
    }
    if (m_session->isLocked().value_or(false)) {
        qInfo() << "Lock: the Mac is already locked";
        settle(true, {});
        return;
    }
    m_locking = true;
    m_attemptsLeft = attempts;
    requestOnce();
}

void SessionGuard::requestOnce()
{
    --m_attemptsLeft;
    if (!m_session->requestLock()) qWarning() << "Lock: macOS refused the lock request";
    m_waited.restart();
    m_poll.start();
}

void SessionGuard::pollLock()
{
    if (m_session->isLocked().value_or(false)) {
        qInfo() << "Lock: the Mac is locked";
        settle(true, {});
        return;
    }
    if (m_waited.elapsed() < m_options.confirmTimeoutMs) return;
    if (m_attemptsLeft > 0) {
        requestOnce();
        return;
    }
    settle(false, QStringLiteral("the screen did not show locked"));
}

void SessionGuard::settle(bool ok, const QString &note)
{
    m_poll.stop();
    m_locking = false;
    if (!m_viewerActive) finishSession(ok || m_clearMarkerAlways); // a viewer that came back during the lock keeps its hold and its marker
    m_clearMarkerAlways = false;
    if (ok) {
        Q_EMIT locked();
    } else {
        qCritical().noquote() << "Lock: locking the Mac failed:" << note;
        Q_EMIT lockFailed(note);
    }
    runWaiters();
}

void SessionGuard::runWaiters()
{
    auto waiters = std::exchange(m_waiters, {});
    for (const auto &waiter : waiters) waiter();
}
}
