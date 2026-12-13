// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "EventPoster.h"
#include "LoginWindowGate.h"

namespace KRdp
{
/**
 * The poster of the login-window worker. Every event goes to a helper child of this binary (`--login-window-input-helper <fd>`)
 * that runs as the on-console session's user id and posts through IOHIDPostEvent: the kernel accepts nothing else at the login
 * window (R8-7). The helper is watched (400 ms answer time), replaced when it hangs or the console user id changes, and its
 * held keys are released. Nothing is posted once the login window has left the console. Logs carry event kinds and return codes only.
 * An idle helper lives until the next event or until the poster is destroyed; the worker mode (Task 6) must destroy the poster at
 * hand-over to a user's session and when it ends. The logic is LoginWindowInputPoster.h (tested on Hal and the Mac); this is its wiring to the real system.
 */
std::unique_ptr<EventPoster> makeLoginWindowIohidPoster();

/**
 * An uncached read of both console signals (and, with \a askDisplays, the number of active displays this process sees) reduced to the
 * worker's decision (LoginWindowGate.h). No window-server connection is made; CGGetActiveDisplayList only counts.
 */
LoginWindowGate readLoginWindowGate(bool askDisplays);

/** One fresh read of both console signals: true only while the login window is on the console (the worker's hand-over check). No window-server call. */
bool loginWindowOnConsole();

/** argv is `<self> --login-window-input-helper <fd>`. */
bool wantsLoginWindowInputHelper(int argc, char **argv);
/** The helper's whole life; returns its exit code (LoginWindowInput::HelperExit). Calls no window-server API. */
int runLoginWindowInputHelper(int argc, char **argv);
}
