// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>

#include <functional>

#include <CoreVideo/CoreVideo.h>

namespace KRdp
{
/**
 * One screen's pictures for the Mac worker. start() may be called again to change the frame rate. Both callbacks
 * run on the worker's main thread. A source that loses its screen keeps trying by itself and only reports the
 * reason once through \a failed.
 */
class FrameSource
{
public:
    struct Geometry {
        QSize pixels; ///< the size of every buffer delivered
        QRect points; ///< the screen's rectangle in the global point space input is posted to
        QString name;
        bool operator==(const Geometry &) const = default;
    };
    using Frame = std::function<void(CVPixelBufferRef image, const Geometry &geometry)>;
    using Failed = std::function<void(const QString &reason)>;

    virtual ~FrameSource() = default;
    virtual void start(int frameRate, Frame frame, Failed failed) = 0;
    virtual void stop() = 0;
};
}
