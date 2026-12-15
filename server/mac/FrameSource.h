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
 * run on the worker's main thread. A source that loses its screen keeps trying by itself; it tells \a failed what
 * went wrong (once per distinct reason) and, when it gives up for good, with a Fatal or PermissionDenied failure.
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
    struct Failure {
        enum class Kind {
            Transient, ///< the source is retrying by itself; for the log
            Fatal, ///< the source has given up: the worker must end
            PermissionDenied, ///< macOS refused Screen Recording: the worker must tell the broker and end
        };
        Kind kind = Kind::Transient;
        QString reason;
    };
    using Frame = std::function<void(CVPixelBufferRef image, const Geometry &geometry)>;
    using Failed = std::function<void(const Failure &failure)>;

    virtual ~FrameSource() = default;
    virtual void start(int frameRate, Frame frame, Failed failed) = 0;
    virtual void stop() = 0;
    /**
     * Deliver the newest picture again (through the Frame callback given to start()), or take one now when there is
     * none yet. A screen that has not changed sends nothing by itself, so a new encoder or a keyframe request needs this.
     * Default: nothing, for sources that always keep moving.
     */
    virtual void resend() {}
    /**
     * Whether the Mac's own pointer is drawn into the pictures (true, the default and today's behaviour) or left out because the
     * client draws it (false). Takes effect at once on a running capture. Default: nothing, for sources with no pointer.
     */
    virtual void setShowsCursor(bool) {}
};
}
