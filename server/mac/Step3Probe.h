// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway (plan 3, Tasks 22 and 23): removed in Task 33.
#pragma once

#include <cstring>

namespace KRdp
{
/** True when the command line is "--step3-probe <name>". The probe branch of main() runs before anything else starts. */
inline bool wantsStep3Probe(int argc, char **argv)
{
    return argc >= 3 && std::strcmp(argv[1], "--step3-probe") == 0;
}

/** Runs one probe and prints "probe: ..." lines. Returns the exit code. */
int runStep3Probe(const char *name);
}
