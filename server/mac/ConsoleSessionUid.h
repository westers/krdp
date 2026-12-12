// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway for the login-window plan A (the probe's iohid-console-uid variant and the A5 input helper share it); removed in plan B.
#pragma once

#include <QString>

#include <functional>
#include <vector>

#include "LoginWindowProbeKeys.h"

namespace KRdp
{
/** IOConsoleUsers (IORegistry root) reduced to plain entries; empty when the property is missing. No window-server call. */
std::vector<ConsoleSessionEntry> readConsoleUsers();

/** Polls IOConsoleUsers until a session is on the console; false after \a timeoutMs. No window-server call. */
bool waitForConsoleSession(int timeoutMs);

/**
 * Becomes the on-console session's gid/uid (setgroups, setgid, setuid, then verifies all four ids). The kernel accepts
 * IOHIDPostEvent only from that uid. \a log gets one line per stage, never a password. Returns 0 = go on (dropped, or already
 * that uid), 5 = no console session or an unusable id, 6 = the drop failed or did not verify.
 */
int dropToConsoleUid(const std::function<void(const QString &)> &log);
}
