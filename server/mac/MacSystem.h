// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "DisplayPower.h"
#include "ScreenSession.h"

namespace KRdp
{
/** The real power management of this Mac (IOKit assertions). */
std::shared_ptr<DisplayPower> makeMacDisplayPower();
/** The real screen lock and session identity of this Mac. */
std::shared_ptr<ScreenSession> makeMacScreenSession();
}
