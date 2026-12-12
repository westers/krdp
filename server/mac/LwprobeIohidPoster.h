// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B.
// lwprobe: removed in plan B (the whole file)
#pragma once

#include <memory>

#include "EventPoster.h"

namespace KRdp
{
/**
 * Route worker, before anything touches the window server: when FARSIDE_LWPROBE_ALLOW_ROOT_WORKER=1 and this process is root,
 * sets QT_ENABLE_REGEXP_JIT=0, waits until a session is on the console (IOConsoleUsers) and then a short settle time. Otherwise
 * does nothing at all.
 */
void lwprobePrepareWorker();

/** Is the login-window helper this worker's poster: route switched on, root, nobody signed in (LwprobeInput::useLoginWindowHelper). */
bool lwprobeLoginWindowInputSelected();

/**
 * A poster that sends every event to a helper child of this binary (`--lw-input-helper <fd>`), which runs as the console
 * session's uid and posts through IOHIDPostEvent. Restarts the helper at most once every 5 s; logs failures at most once every
 * 5 s with the return code, never a key code or text.
 */
std::unique_ptr<EventPoster> makeLwprobeIohidPoster();

/** argv is `<self> --lw-input-helper <fd>`. */
bool wantsLwprobeInputHelper(int argc, char **argv);
/** The helper's whole life; returns its exit code (LwprobeInput::HelperExit). Calls no window-server API. */
int runLwprobeInputHelper(int argc, char **argv);
}
