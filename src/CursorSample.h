// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QImage>
#include <QPoint>

namespace KRdp
{
/** One cursor report of a capture stream, in that stream's pixels. */
struct CursorSample {
    QPoint position;
    QPoint hotspot;
    QImage texture; ///< null: shape unchanged
    bool visible = true; ///< false: no cursor on this stream (hidden, or on another output)
};
}
