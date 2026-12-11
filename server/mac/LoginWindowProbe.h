// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
#pragma once

#include <QByteArray>
#include <QStringList>

#include <cstring>

namespace KRdp
{
/** True when the command line is "--lw-probe <name>". The probe branch of main() runs before anything else starts. */
inline bool wantsLoginWindowProbe(int argc, char **argv)
{
    return argc >= 3 && std::strcmp(argv[1], "--lw-probe") == 0;
}

/**
 * Runs one probe (env displays capture sleepwake type encode pam) and prints "ISO-time name key=value ..." lines to stdout.
 * Returns 0 ok, 2 unknown name or bad arguments, 3 refused (a user is signed in, or pam without root), 1 the probe failed.
 */
int runLoginWindowProbe(const QByteArray &name, const QStringList &rest);
}
