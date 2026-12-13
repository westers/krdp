// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The login-window worker's input poster: every event goes to the input helper, and nothing goes anywhere once the login window has left
// the console. Pure (the helper spawn, the console reads, the clock and the sleep are injected), so Hal and the Mac test it.
#pragma once

#include <QString>

#include <QStringList>

#include <functional>
#include <utility>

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
    std::function<void(const QString &)> logError; ///< the one line per failure streak; empty: \a log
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
/**
 * Lifetime: an idle helper lives until the next event or until this poster is destroyed; nothing polls it. The login-window worker
 * (Task 6) must destroy the poster when the worker hands over to the user's session or ends, so no helper outlives the login window.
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
        if (m_consoleOk) m_consoleLeftLogged = false; // the next departure is a new transition
        m_consoleAt = now;
        m_consoleKnown = true;
        return m_consoleOk;
    }

    void consoleLeft()
    {
        m_held.clear(); // never released into a user's session
        m_helper.stop(HelperProcess::How::Kill);
        if (!std::exchange(m_consoleLeftLogged, true)) m_deps.log(QStringLiteral("Input (login window): the login window is no longer on the console; input is dropped")); // once per transition, never throttled away
    }

    void deliver(const Message &message)
    {
        const bool isDown = (message.type == Message::Type::Key || message.type == Message::Type::Button) && message.down;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!ensureHelper()) {
                drop(message);
                return;
            }
            const Reply reply = m_helper.sendAndWait(message);
            if (reply == Reply::Posted) {
                m_held.note(message);
                m_backoff.reset();
                m_restartLimit.setInterval(m_backoff.intervalMs());
                if (const QString line = m_streak.noteSuccess(); !line.isEmpty()) m_deps.log(QStringLiteral("Input (login window): ") + line);
                resumed();
                return;
            }
            if (reply == Reply::Lost) {
                if (isDown) m_held.note(message); // it may have been delivered: the next helper releases it first
                m_helper.stop(HelperProcess::How::Kill);
                helperFailed(QStringLiteral("no answer from the helper"));
                drop(message);
                return;
            }
            m_helper.stop(HelperProcess::How::Polite); // refused: the helper is leaving; reap it
            // One immediate fresh helper per RestartIntervalMs; a kernel that keeps refusing does not start two helpers per event.
            if (!m_refusalRetry.allow(m_deps.nowMs())) {
                drop(message);
                return;
            }
            m_restartLimit = Throttle{m_backoff.intervalMs()};
        }
    }

    bool ensureHelper()
    {
        const bool hadHelper = m_helper.pid() > 0;
        if (m_helper.running()) return true;
        if (hadHelper) helperFailed(m_helper.lastEnd()); // it ended by itself since the last event
        if (!m_restartLimit.allow(m_deps.nowMs())) return false;
        // The new helper becomes the CURRENT console uid, whatever the event kind and however fresh the last read was.
        if (!consoleOk(true)) {
            consoleLeft();
            return false;
        }
        if (!m_helper.start()) {
            logLimited(QStringLiteral("cannot start the helper"));
            helperFailed(m_helper.lastEnd());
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

    /** One failed start, exit or lost helper: the next start waits longer, and the third in a row is logged as an error once. */
    void helperFailed(const QString &how)
    {
        m_backoff.noteFailure();
        m_restartLimit.setInterval(m_backoff.intervalMs());
        const QString line = m_streak.noteFailure(how);
        if (line.isEmpty()) return;
        const QString full = QStringLiteral("Input (login window): ") + line;
        if (m_deps.logError) m_deps.logError(full);
        else m_deps.log(full);
    }

    /** An event that was not delivered (restart limit, start failure, lost, refused twice): counted by kind, never described. */
    void drop(const Message &message)
    {
        if (m_consoleLeftLogged) return; // the console-left line already says input is dropped
        ++m_dropped[int(message.type)];
        const qint64 now = m_deps.nowMs();
        if (m_dropLog.allow(now)) m_deps.log(QStringLiteral("Input (login window): not delivered so far: %1").arg(droppedText()));
    }
    void resumed()
    {
        if (!droppedAny()) return;
        m_deps.log(QStringLiteral("Input (login window): delivery resumed after dropping %1").arg(droppedText()));
        for (int &count : m_dropped) count = 0;
    }
    bool droppedAny() const
    {
        for (const int count : m_dropped) if (count != 0) return true;
        return false;
    }
    QString droppedText() const
    {
        static const char *const names[] = {"", "key", "pointer", "button", "scroll"};
        QStringList parts;
        for (int type = 1; type <= 4; ++type) {
            if (m_dropped[type] != 0) parts << QStringLiteral("%1 %2").arg(QLatin1String(names[type])).arg(m_dropped[type]);
        }
        return parts.join(QStringLiteral(", "));
    }

    void logLimited(const QString &text)
    {
        if (m_logLimit.allow(m_deps.nowMs())) m_deps.log(QStringLiteral("Input (login window): ") + text);
    }

    PosterDeps m_deps;
    HelperProcess m_helper;
    HeldInput m_held;
    Throttle m_restartLimit{RestartIntervalMs};
    RestartBackoff m_backoff;
    FailureStreak m_streak;
    Throttle m_refusalRetry{RestartIntervalMs};
    Throttle m_logLimit{LogIntervalMs};
    Throttle m_dropLog{LogIntervalMs};
    int m_dropped[5] = {0, 0, 0, 0, 0}; ///< by Message::Type: 1 key, 2 pointer, 3 button, 4 scroll
    bool m_consoleLeftLogged = false;
    bool m_consoleKnown = false;
    bool m_consoleOk = false;
    qint64 m_consoleAt = 0;
};
}
