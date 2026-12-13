// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The login-window worker's go/no-go decision, pure: the console reads and the display count are passed in.
#pragma once

#include <optional>

#include "LoginWindowInputProtocol.h"

namespace KRdp
{
/** What the login-window worker does at a decision point (before it greets the broker, before it captures). */
enum class LoginWindowGate {
    Go, ///< the login window is on the console (and, when asked, a display is visible)
    Wait, ///< the console cannot be read or has no session yet: do not greet, do not capture, end cleanly (launchd starts a fresh worker)
    UserOwnsConsole, ///< a user owns the console: never greet, never capture a user's desktop, end cleanly
    NoDisplays, ///< this process sees no display (an ssh or other non-console context): end with LoginWindowExit::NoDisplays
};

/** Exit codes of the login-window worker mode beyond 0 (clean), 1 (failure) and 2 (usage, not root). */
namespace LoginWindowExit
{
inline constexpr int UserOwnsConsole = 0; ///< a clean end: the console is not (or no longer) the login window's
inline constexpr int NoDisplays = 75; ///< no display visible to this process: not in the console session (EX_TEMPFAIL)
}

/**
 * \a activeDisplays is empty when the caller does not ask about displays (before the greeting) and the count when it does (before capture).
 * A user is on the console when the store names a user or a non-root uid, or the registry says login is done.
 */
inline LoginWindowGate loginWindowGate(const LoginWindowInput::ConsoleView &view, std::optional<unsigned> activeDisplays)
{
    if (LoginWindowInput::loginWindowStillOnConsole(view)) return activeDisplays && *activeDisplays == 0 ? LoginWindowGate::NoDisplays : LoginWindowGate::Go;
    const bool storeSaysUser = view.storeReadable && ((!view.scName.isEmpty() && view.scName != QLatin1String("loginwindow")) || view.scUid != 0);
    const bool registrySaysUser = view.session && view.session->onConsole && view.session->loginDone.has_value() && *view.session->loginDone;
    return storeSaysUser || registrySaysUser ? LoginWindowGate::UserOwnsConsole : LoginWindowGate::Wait;
}
}
