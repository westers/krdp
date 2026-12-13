// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

#include "DisplayPower.h"
#include "ScreenSession.h"
#include "SessionMarker.h"

namespace KRdp
{
struct SessionGuardOptions {
    bool lockOnDisconnect = true; ///< off: nothing is locked (the recovery lever, Ruling R7)
    int lockDelayMs = 1000; ///< a viewer gone this long is a disconnect; a shorter gap is a blip (Ruling R3)
    int confirmPollMs = 100; ///< how often the lock state is read while a lock is confirmed
    int confirmTimeoutMs = 2500; ///< per attempt (Ruling R8)
    int attempts = 3; ///< lock requests when nobody waits for the answer
    int rewakeMs = 2000; ///< while a viewer watches, a sleeping display is woken this often
};

/**
 * All the wake and lock decisions of the Mac worker (plan 3, rulings R1 to R8). The worker tells it what the broker's
 * DisplayPolicy says and when the worker ends; the guard talks to the Mac only through the three seams.
 *
 *  - A viewer becomes active: the session marker is written, the display is woken and held awake (unless wake is switched off).
 *  - A sleeping display is woken again every rewakeMs while a viewer watches.
 *  - The last viewer goes: after lockDelayMs the screen is locked (confirmed by reading it), the hold is released, the marker removed.
 *  - The worker ends: the screen is locked at once, with one bounded attempt, and only then done() runs.
 *  - A worker that starts and finds a marker of this boot and login locks the screen (the last worker died during a session).
 * Everything runs on the thread of the object. Nothing here logs a key or a character; the identity is a boot time and a login number.
 */
class SessionGuard : public QObject
{
    Q_OBJECT
public:
    using Options = SessionGuardOptions;

    SessionGuard(std::shared_ptr<DisplayPower> power, std::shared_ptr<ScreenSession> session, std::unique_ptr<SessionMarker> marker,
                 const Options &options = Options(), QObject *parent = nullptr);
    ~SessionGuard() override;

    /** What the broker's DisplayPolicy says. Calling it again with the same values changes nothing. The lock timer and the session marker follow
     * `connected` (a minimised client is still connected); the display hold follows `active`. The two-argument form means connected = active. */
    void setViewerPolicy(bool active, bool wakeEnabled, bool connected);
    void setViewerPolicy(bool active, bool wakeEnabled) { setViewerPolicy(active, wakeEnabled, active); }
    /** Call once when the worker starts: locks the screen when the previous worker died during a session. */
    void recoverFromCrash();
    /** The worker is ending for any reason. Locks if a session was open, then calls \a done (always, within about confirmTimeoutMs). */
    void ending(std::function<void()> done);

    bool viewerActive() const { return m_viewerActive; }
    bool holdingAwake() const { return m_hold; }
    bool sessionOpen() const { return m_sessionOpen; }

Q_SIGNALS:
    /** A lock was confirmed (or the screen was already locked). */
    void locked();
    /** Every attempt of a lock ended without the screen showing locked. Also logged as an error. */
    void lockFailed(const QString &reason);

private:
    void applyWake(bool enabled);
    void rewake();
    void openSession();
    void finishSession(bool clearMarker = true);
    void releaseHold();
    void startLock(int attempts, bool clearMarkerAlways, std::function<void()> done);
    void requestOnce();
    void pollLock();
    void settle(bool ok, const QString &note);
    void runWaiters();

    std::shared_ptr<DisplayPower> m_power;
    std::shared_ptr<ScreenSession> m_session;
    std::unique_ptr<SessionMarker> m_marker;
    Options m_options;
    QTimer m_delay;
    QTimer m_poll;
    QTimer m_rewake;
    QElapsedTimer m_waited;
    std::vector<std::function<void()>> m_waiters;
    int m_attemptsLeft = 0;
    bool m_viewerActive = false;
    bool m_wakeEnabled = false;
    bool m_hold = false;
    bool m_sessionOpen = false;
    bool m_locking = false;
    bool m_clearMarkerAlways = false;
    bool m_rewakeLogged = false;
};
}
