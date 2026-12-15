// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>

#include "FrameSource.h"
#include "ScreenStream.h"

namespace KRdp
{
struct CaptureTiming {
    int initialFrameMs = 1000; ///< no picture yet after this: take one by snapshot
    int stallMs = 5000; ///< no sign of life for this long: restart the stream
    int settleMs = 500; ///< display changes this close together restart once
    int restartMinMs = 500; ///< the pause before the first restart, doubled up to restartMaxMs
    int restartMaxMs = 5000;
    int maxFailures = 6; ///< restarts in a row without a sign of life, then the source gives up
};

/**
 * Keeps one screen capture running: a new stream after the old one ended (with a growing pause), after the display
 * changed (once it settles), or after it went silent; a first picture even when the screen never changes; the newest
 * picture again on request. No macOS API in here: a ScreenStream does the capturing, so all of this is tested with a fake.
 *
 * A stream that is quiet is not a stream that is dead. Real ScreenCaptureKit (gate A) delivers one sample after open and
 * then nothing on a static screen, so liveness of a quiet stream is proven by successful snapshots, not by samples: a
 * successful snapshot restarts the silence clock
 * (it proves the screen is readable) while it leaves the failure count alone. A snapshot is taken whenever neither the
 * stream nor a snapshot was heard for max(initialFrameMs, stallMs/3), whether or not the stream ever sent a picture.
 * Restart after Timing::stallMs only when the stream is silent and the snapshots fail too. Snapshots may lack the
 * cursor, so once the stream delivered a picture a snapshot only proves life and the newest stream picture is resent.
 */
class CaptureSupervisor : public QObject
{
    Q_OBJECT
public:
    using Timing = CaptureTiming;
    using StreamFactory = std::function<std::unique_ptr<ScreenStream>()>;

    explicit CaptureSupervisor(StreamFactory factory, Timing timing = {}, QObject *parent = nullptr);
    ~CaptureSupervisor() override;

    /** Starts, or restarts at the new \a frameRate when already running. */
    void start(int frameRate, FrameSource::Frame frame, FrameSource::Failed failed);
    void stop();
    void resend();
    /**
     * The pointer is in the pictures (true) or the client draws it (false). Applies to the running stream and to every later one. A
     * change drops the kept picture: it was taken with the other setting, so the next resend() takes a snapshot.
     */
    void setShowsCursor(bool shows);
    /** A display was added, removed or reconfigured. */
    void displayChanged();
    /** Streams opened so far (tests). */
    int streamsOpened() const { return m_opened; }

private:
    void open();
    void closeStream();
    void restartNow(const QString &reason);
    void streamStopped(quint64 generation, const QString &reason, bool permissionDenied);
    void alive(quint64 generation);
    void gotFrame(CVPixelBufferRef image, const FrameSource::Geometry &geometry, bool fromSnapshot = false);
    void takeSnapshot(quint64 generation);
    void armQuiet();
    int quietMs() const;
    void checkStall();
    void scheduleRestart(const QString &reason);
    void report(FrameSource::Failure::Kind kind, const QString &reason);
    void keep(CVPixelBufferRef image, const FrameSource::Geometry &geometry);
    void forgetPicture();

    StreamFactory m_factory;
    Timing m_timing;
    std::unique_ptr<ScreenStream> m_stream;
    FrameSource::Frame m_frame;
    FrameSource::Failed m_failed;
    int m_frameRate = 60;
    bool m_running = false;
    bool m_showsCursor = true;
    quint64 m_generation = 0; ///< events of an older stream are ignored
    int m_opened = 0;
    int m_failures = 0; ///< restarts in a row without a sign of life
    int m_delayMs = 0;
    bool m_gotFrame = false; ///< a picture reached the consumer (stream or snapshot)
    bool m_streamFrame = false; ///< the stream itself delivered a picture
    bool m_streamSeen = false; ///< the stream said anything at all (picture or "nothing changed")
    bool m_loggedSnapshotPath = false;
    QElapsedTimer m_opening;
    CVPixelBufferRef m_last = nullptr;
    FrameSource::Geometry m_lastGeometry;
    QString m_lastReported;
    QElapsedTimer m_silence;
    QTimer m_initialTimer;
    QTimer m_stallTimer;
    QTimer m_settleTimer;
    QTimer m_restartTimer;
    QString m_restartReason;
};
}
