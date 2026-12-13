// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The console session as the registry reports it (IOConsoleUsers). No window-server call.
#pragma once

#include <QString>

#include <functional>
#include <vector>

#include "ConsoleSessionEntry.h"

namespace KRdp
{
/** IOConsoleUsers (IORegistry root) reduced to plain entries; empty when the property is missing. No window-server call. */
std::vector<ConsoleSessionEntry> readConsoleUsers();

/** One read, no wait: is a session on the console right now. */
bool consoleSessionPresent();

/** Polls IOConsoleUsers until a session is on the console; false after \a timeoutMs. No window-server call. */
bool waitForConsoleSession(int timeoutMs);

/**
 * Becomes the on-console session's gid/uid (setgroups, setgid, setuid, then verifies all four ids). The kernel accepts
 * IOHIDPostEvent only from that uid. \a log gets one line per stage, never a password. Returns 0 = go on (dropped, or already
 * that uid), 5 = no console session or an unusable id, 6 = the drop failed or did not verify.
 */
int dropToConsoleUid(const std::function<void(const QString &)> &log);
}
