// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QPointF>

#include "ConsoleWorkerWire.h"

namespace KRdp
{
/** Where the Mac worker puts the client's input. \a position is already in global points. */
class InputSink
{
public:
    virtual ~InputSink() = default;
    virtual void inject(const ConsoleWorkerWire::Input &input, const QPointF &position) = 0;
    /** Release every key and button still down. */
    virtual void releaseAll() = 0;
    /** The worker is done with input (it ended, or the login window left the console): end the input path and everything it started. Safe twice; later input is dropped. */
    virtual void close() {}
};
}
