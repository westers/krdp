// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QRect>
#include <QSize>
#include <QString>

#include <functional>

#include <CoreVideo/CoreVideo.h>

#include "FrameSource.h"

namespace KRdp
{
/**
 * One capture stream of the main display. Everything happens on the worker's main thread: start() returns at once and
 * the stream reports through \a Events later. A stream is used once: after it stopped (itself or through stop()) the
 * supervisor drops it and makes a new one.
 */
class ScreenStream
{
public:
    struct Events {
        /** A new picture. The image is valid only during the call: retain it to keep it. */
        std::function<void(CVPixelBufferRef image, const FrameSource::Geometry &geometry)> frame;
        /** The stream is alive: called for every sample it delivers, a picture or "nothing changed". Real ScreenCaptureKit delivers
         *  one sample after open and then nothing on a static screen, so this is not a heartbeat: a quiet stream is proven alive
         *  by successful snapshots (CaptureSupervisor). */
        std::function<void()> alive;
        /** The stream ended or could not start. \a permissionDenied: macOS refused Screen Recording. */
        std::function<void(const QString &reason, bool permissionDenied)> stopped;
    };
    /** The same shape as Events::frame, for snapshot(): a null image says the picture could not be taken. */
    using Snapshot = std::function<void(CVPixelBufferRef image, const FrameSource::Geometry &geometry)>;

    virtual ~ScreenStream() = default;
    virtual void start(int frameRate, Events events) = 0;
    virtual void stop() = 0;
    /** One picture of the display right now, whatever the stream is doing (the stream must have been started). */
    virtual void snapshot(Snapshot done) = 0;
    /** Draw the Mac's pointer into the pictures or not, now and for the pictures that follow. Default: nothing. */
    virtual void setShowsCursor(bool) {}
};

/**
 * The geometry of a display for the encoder and for input: both pixel sides even (4:2:0 video), the screen's
 * rectangle in global points as it is. \a nativePixels is the display's real resolution.
 */
inline FrameSource::Geometry makeGeometry(const QRect &pointsRect, const QSize &nativePixels, quint32 displayId)
{
    return {QSize(nativePixels.width() & ~1, nativePixels.height() & ~1), pointsRect, QStringLiteral("Display %1").arg(displayId)};
}
}
