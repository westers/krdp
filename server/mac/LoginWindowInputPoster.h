// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The login-window worker's input poster: every event goes to the input helper, and nothing goes anywhere once the login window has left
// the console. Pure (the helper spawn, the console reads, the clock and the sleep are injected), so Hal and the Mac test it.
#pragma once

#include <QString>

#include <functional>

#include "EventPoster.h"
#include "LoginWindowHelperProcess.h"

namespace KRdp::LoginWindowInput
{
struct PosterDeps
{
    HelperSpawner spawn;
    std::function<ConsoleView()> readConsole; ///< a fresh read of both signals, every call
    std::function<qint64()> nowMs; ///< monotonic
    std::function<void(const QString &)> log; ///< event kinds and return codes only
    std::function<void(int)> sleepMs; ///< the pause after a typed-character tap
    HelperTimings timings;
    HelperProcess::WaitFn waitPid; ///< empty: the real waitpid
};

/**
 * Review Focus 3: the client's password characters must never reach a user's desktop. Keys and buttons read the console uncached before
 * they are sent, and again before a second helper is started after a refusal; pointer moves and scrolls may use a read at most
 * ConsoleCheckMs old. When the login window is not on the console the event is dropped, the helper is killed and what was believed
 * held is forgotten (a release posted into a user's session is not ours to send). Review Focus 2: a helper that dies, hangs or is
 * replaced has its held keys released by the next helper, before anything else, and only while the login window is still on the console.
 */
class LoginWindowInputPoster final : public EventPoster
{
public:
    explicit LoginWindowInputPoster(PosterDeps deps)
        : m_deps(std::move(deps))
        , m_helper(m_deps.spawn, [this](const QString &line) { logLimited(line); }, m_deps.timings, m_deps.waitPid)
    {
    }
    ~LoginWindowInputPoster() override { m_helper.stop(HelperProcess::How::Polite); }

    void post(const PlannedEvent &event) override
    {
        m_helper.reapAbandoned();
        if (const auto message = fromPlanned(event)) {
            handle(*message);
        } else {
            logLimited(QStringLiteral("an event of kind %1 is not posted on this path").arg(int(event.kind)));
        }
        if (event.pauseAfterMs != 0) m_deps.sleepMs(int(event.pauseAfterMs));
    }

    const HelperProcess &helper() const { return m_helper; }

private:
    void handle(const Message &message)
    {
        const bool typed = message.type == Message::Type::Key || message.type == Message::Type::Button;
        if (!consoleOk(typed)) {
            consoleLeft();
            return;
        }
        deliver(message);
    }

    bool consoleOk(bool fresh)
    {
        const qint64 now = m_deps.nowMs();
        if (!fresh && m_consoleKnown && now - m_consoleAt < ConsoleCheckMs) return m_consoleOk;
        m_consoleOk = loginWindowStillOnConsole(m_deps.readConsole());
        m_consoleAt = now;
        m_consoleKnown = true;
        return m_consoleOk;
    }

    void consoleLeft()
    {
        m_held.clear(); // never released into a user's session
        m_helper.stop(HelperProcess::How::Kill);
        logLimited(QStringLiteral("the login window is no longer on the console; input is dropped"));
    }

    void deliver(const Message &message)
    {
        const bool isDown = (message.type == Message::Type::Key || message.type == Message::Type::Button) && message.down;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (attempt > 0 && !consoleOk(true)) { // a second helper starts as the NEW console uid: ask again, uncached, first
                consoleLeft();
                return;
            }
            if (!ensureHelper()) return;
            const Reply reply = m_helper.sendAndWait(message);
            if (reply == Reply::Posted) {
                m_held.note(message);
                return;
            }
            if (reply == Reply::Lost) {
                if (isDown) m_held.note(message); // it may have been delivered: the next helper releases it first
                m_helper.stop(HelperProcess::How::Kill);
                return;
            }
            m_helper.stop(HelperProcess::How::Polite); // refused: the helper is leaving; reap it
            // One immediate fresh helper per RestartIntervalMs; a kernel that keeps refusing does not start two helpers per event.
            if (!m_refusalRetry.allow(m_deps.nowMs())) return;
            m_restartLimit = Throttle{RestartIntervalMs};
        }
    }

    bool ensureHelper()
    {
        if (m_helper.running()) return true;
        if (!m_restartLimit.allow(m_deps.nowMs())) return false;
        if (!m_helper.start()) {
            logLimited(QStringLiteral("cannot start the helper"));
            return false;
        }
        // A helper that died or hung may have left keys down on the whole Mac: the new one releases them before anything else.
        for (const Message &release : m_held.releases()) {
            if (!consoleOk(true)) {
                consoleLeft();
                return false;
            }
            if (m_helper.sendAndWait(release) != Reply::Posted) {
                logLimited(QStringLiteral("a release was not posted"));
                m_helper.stop(HelperProcess::How::Kill);
                return false; // still believed held: the next helper tries again
            }
        }
        m_held.clear();
        return true;
    }

    void logLimited(const QString &text)
    {
        if (m_logLimit.allow(m_deps.nowMs())) m_deps.log(QStringLiteral("Input (login window): ") + text);
    }

    PosterDeps m_deps;
    HelperProcess m_helper;
    HeldInput m_held;
    Throttle m_restartLimit{RestartIntervalMs};
    Throttle m_refusalRetry{RestartIntervalMs};
    Throttle m_logLimit{LogIntervalMs};
    bool m_consoleKnown = false;
    bool m_consoleOk = false;
    qint64 m_consoleAt = 0;
};
}
