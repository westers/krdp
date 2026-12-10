// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "InputEnvironment.h"

namespace KRdp
{
/** The real environment: session lock state, current keyboard layout and secure-input state of this Mac. Main thread only. */
std::shared_ptr<const InputEnvironment> makeMacInputEnvironment();
}
