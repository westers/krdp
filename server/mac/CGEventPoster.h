// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "EventPoster.h"

namespace KRdp
{
/**
 * The poster that really drives this Mac: CGEvent through a HID-system-state source to the HID event tap (what the spike's
 * unlock probe used at the lock screen). Needs the Accessibility permission; without it macOS discards the events silently.
 * The only code in the server that creates or posts a CGEvent.
 */
std::unique_ptr<EventPoster> makeCGEventPoster();
}
