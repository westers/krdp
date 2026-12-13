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
    ConsoleGate, ///< the login-window gate or watch ended it (a user owns the console, no displays)
    LastReason = ConsoleGate,
};

/** L5: true only for a broker refusal. Permission, capture and encoder failures wait out launchd's throttle as before. */
inline bool retryAfterFinish(FinishReason reason)
{
    return reason == FinishReason::BrokerRefused;
}

/** How long to wait before the \a refusals-th try after a refusal: 1 s, 2 s, then 5 s steady. */
inline int refusalBackOffMs(int refusals)
{
    if (refusals <= 1) return 1000;
    return refusals == 2 ? 2000 : 5000;
}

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
