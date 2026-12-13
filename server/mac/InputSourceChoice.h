// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QLatin1StringView>
#include <QString>

#include <optional>
#include <utility>

namespace KRdp
{
/**
 * Whether a worker started with --source <name> posts real input to this Mac. Only real capture does: a test-pattern
 * (or any other, or unknown) worker never moves this Mac's pointer or types into it (Ruling R2 of plan 2b-ii).
 */
inline bool usesRealInput(const QString &sourceName)
{
    return sourceName == QLatin1String("capture");
}

/** Whether the worker may wake, hold awake and lock this Mac (SessionGuard): only the worker with the real screen; a test-pattern worker never does. */
inline bool guardsRealScreen(const QString &sourceName)
{
    return usesRealInput(sourceName);
}

/** Which console a worker serves: the signed-in user's desktop or the login window (the root LoginWindow agent). */
enum class SeatMode { User, LoginWindow };

inline std::optional<SeatMode> parseSeat(const QString &value)
{
    if (value == QLatin1String("user")) return SeatMode::User;
    if (value == QLatin1String("login-window")) return SeatMode::LoginWindow;
    return std::nullopt;
}

/** The lock half of the guard: never at the login window, where a disconnect must not send Ctrl-Cmd-Q into a password field. */
inline bool lockAllowed(SeatMode seat, bool lockOnDisconnect)
{
    return seat == SeatMode::User && lockOnDisconnect;
}

/** Why a worker ended. Only a refusal by the broker is tried again inside the process; every other ending keeps launchd's restart. */
enum class FinishReason {
    Requested, ///< SIGTERM or a caller's stop
    BrokerStopped, ///< the broker sent Stop
    BrokerRefused, ///< the broker closed on this worker before it sent a single record (L5: it did not expect a worker yet)
    BrokerLost, ///< the broker went away after it had spoken
    InvalidRecord, ///< a malformed or oversize record from the broker
    PermissionMissing, ///< macOS has not allowed screen recording or accessibility
    CaptureFatal, ///< screen capture failed for good
    EncoderFailed, ///< the video encoder would not open or kept failing
    ConsoleGate, ///< the login-window gate or watch ended it because a user owns the console (both signals say so)
    NoDisplays, ///< the login-window worker saw no display at capture time: it waits in the process and tries again (never an exit)
    ConsoleUnconfirmed, ///< the login-window gate could not confirm the login window at the greeting or at capture start: wait in the process
    ConsoleUnreadable, ///< the console watch read "not the login window" twice and no user was confirmed: stop input and frames, exit 1
    LastReason = ConsoleUnreadable,
};

/** L5: true for a broker refusal, for "no display yet" and for "console not confirmed yet" (the login-window worker waits). Permission, capture and encoder failures wait out launchd's throttle as before. */
inline bool retryAfterFinish(FinishReason reason)
{
    return reason == FinishReason::BrokerRefused || reason == FinishReason::NoDisplays || reason == FinishReason::ConsoleUnconfirmed;
}

/**
 * The exit code a worker ends the process with, or nothing when it retries inside the process (retryAfterFinish). The user worker's plist
 * restarts it always. The LoginWindow plist restarts only after a NON-ZERO exit, so there 0 means "do not come back": it is used only when
 * a user owns the console (this launch has nothing left to do) and for SIGTERM. Every other end while the login window may still be up
 * exits 1, so launchd starts a worker again after its throttle and the remote owner is never left without one.
 */
inline std::optional<int> workerExitCode(SeatMode seat, FinishReason reason)
{
    if (retryAfterFinish(reason)) return std::nullopt;
    if (seat == SeatMode::User) {
        switch (reason) {
        case FinishReason::Requested:
        case FinishReason::BrokerStopped:
        case FinishReason::ConsoleGate:
            return 0;
        default:
            return 1;
        }
    }
    switch (reason) {
    case FinishReason::Requested:
    case FinishReason::ConsoleGate:
        return 0;
    default:
        return 1;
    }
}

/** How often the login-window worker re-reads the console while a client is attached: input and frames stop within about this long of the console moving to a user. */
inline constexpr int LoginWindowWatchMs = 100;

/** How long to wait before the \a refusals-th try after a refusal: 1 s, 2 s, then 5 s steady. */
inline int refusalBackOffMs(int refusals)
{
    if (refusals <= 1) return 1000;
    return refusals == 2 ? 2000 : 5000;
}

/**
 * The wait between tries after the broker refused a worker (L5), kept apart from the poll timer of the attempt loop: that timer stays at
 * one second for the login-window gate and the console-owner check. The wait starts over when the broker accepts a worker, when the gate
 * result changes or when the console owner changes (the situation the refusal was about is gone).
 */
class RefusalBackoff
{
public:
    /** The broker refused a worker at \a nowMs: the next try is due after the next step of 1 s, 2 s, 5 s, 5 s... */
    void refused(qint64 nowMs)
    {
        m_dueMs = nowMs + refusalBackOffMs(++m_refusals);
    }
    /** The broker accepted a worker. */
    void accepted() { reset(); }
    /** What the loop sees on a tick: the gate result (any number, 0 outside the login window) and the console owner's uid. A change starts over. */
    void observe(int gate, uint owner)
    {
        if (m_seen && (gate != m_gate || owner != m_owner)) reset();
        m_seen = true;
        m_gate = gate;
        m_owner = owner;
    }
    bool mayTry(qint64 nowMs) const { return m_refusals == 0 || nowMs >= m_dueMs; }
    int refusals() const { return m_refusals; }

private:
    void reset()
    {
        m_refusals = 0;
        m_dueMs = 0;
    }
    int m_refusals = 0;
    qint64 m_dueMs = 0;
    bool m_seen = false;
    int m_gate = 0;
    uint m_owner = 0;
};

/** The console shows a named user that is not this worker's user (fast user switching, L3). The login window and nobody are not "another user". */
inline bool anotherUserOwnsTheConsole(const QString &consoleName, uint consoleUid, uint myUid)
{
    if (consoleName.isEmpty() || consoleName == QLatin1String("loginwindow") || consoleUid == 0) return false;
    return consoleUid != myUid;
}

/** L3 for the attempt loop: while another user owns the console the worker is not created at all (so it cannot wake, hold awake or lock), and says so once. */
class OtherUserQuiet
{
public:
    enum class Verdict { Proceed, QuietFirst, Quiet };
    Verdict tick(const QString &consoleName, uint consoleUid, uint myUid)
    {
        if (!anotherUserOwnsTheConsole(consoleName, consoleUid, myUid)) {
            m_logged = false;
            return Verdict::Proceed;
        }
        return std::exchange(m_logged, true) ? Verdict::Quiet : Verdict::QuietFirst;
    }

private:
    bool m_logged = false;
};

/** The value of --lock-on-disconnect: true for "on", false for "off", nothing for anything else (the worker then exits 2). */
inline std::optional<bool> parseLockOnDisconnect(const QString &value)
{
    if (value == QLatin1String("on")) return true;
    if (value == QLatin1String("off")) return false;
    return std::nullopt;
}
}
