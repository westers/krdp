// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <memory>

#include "ScreenStream.h"

namespace KRdp
{
/** A ScreenCaptureKit stream of the main display (the only file that talks to ScreenCaptureKit). */
std::unique_ptr<ScreenStream> makeScreenCaptureKitStream(bool showsCursor = true);
}
