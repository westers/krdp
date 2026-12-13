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
    NoDisplays, ///< this process sees no display yet (the login screen is not up, or an ssh context): the worker WAITS and keeps polling, it never exits for this
};

/**
 * Exit codes of the login-window worker mode: 0 is the one normal end (a user owns the console, or the login window left); launchd does not
 * restart it. 1 is a failure and 2 is usage or not root (only a broken plist causes it). "No displays" is not an exit: the worker waits.
 */
namespace LoginWindowExit
{
inline constexpr int UserOwnsConsole = 0; ///< a clean end: the console is not (or no longer) the login window's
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

/**
 * The same decision with the display count read lazily: the console is read first and the displays only when the console part says Go and
 * \a askDisplays is true. Before the login window is confirmed on the console no display call is made at all (R3a).
 */
template<class ReadView, class ReadDisplays>
LoginWindowGate loginWindowGateLazy(ReadView readView, ReadDisplays readDisplays, bool askDisplays)
{
    const LoginWindowInput::ConsoleView view = readView();
    const LoginWindowGate console = loginWindowGate(view, std::nullopt);
    if (console != LoginWindowGate::Go || !askDisplays) return console;
    return loginWindowGate(view, std::optional<unsigned>(readDisplays()));
}
}
