// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "MacCursorFeed.h"

namespace KRdp::MacCursor
{
/**
 * The Mac's live cursor (the only file pair that talks to the window server about it). The reader tries a private window-server
 * call first and the public AppKit one second. Every private function is looked up with dlsym when the reader is made and may be
 * missing; nothing is linked against a private symbol. A call that is missing or fails is an empty answer, never a crash.
 */
std::unique_ptr<CursorReader> makeMacCursorReader();

/** The private reader alone (tests ask each of the two on its own). */
std::unique_ptr<CursorReader> makePrivateCursorReader();
/** The public AppKit reader alone. */
std::unique_ptr<CursorReader> makeAppKitCursorReader();
}
