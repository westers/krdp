// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CaptureSupervisor.h"

#include <QDebug>

#include <algorithm>

namespace KRdp
{
CaptureSupervisor::CaptureSupervisor(StreamFactory factory, Timing timing, QObject *parent)
    : QObject(parent)
    , m_factory(std::move(factory))
    , m_timing(timing)
{
    for (QTimer *timer : {&m_initialTimer, &m_settleTimer, &m_restartTimer}) timer->setSingleShot(true);
    m_initialTimer.setInterval(m_timing.initialFrameMs);
    m_settleTimer.setInterval(m_timing.settleMs);
    m_stallTimer.setInterval(std::max(10, m_timing.stallMs / 5));
    connect(&m_initialTimer, &QTimer::timeout, this, [this] { takeSnapshot(m_generation); });
    connect(&m_stallTimer, &QTimer::timeout, this, &CaptureSupervisor::checkStall);
    connect(&m_settleTimer, &QTimer::timeout, this, [this] { restartNow(QStringLiteral("the display changed")); });
    connect(&m_restartTimer, &QTimer::timeout, this, [this] {
        closeStream();
        open();
    });
}

CaptureSupervisor::~CaptureSupervisor()
{
    stop();
}

void CaptureSupervisor::start(int frameRate, FrameSource::Frame frame, FrameSource::Failed failed)
{
    const bool wasRunning = m_running;
    m_frameRate = frameRate;
    m_frame = std::move(frame);
    m_failed = std::move(failed);
    m_running = true;
    m_restartTimer.stop(); // a pending restart would close the stream opened below
    if (wasRunning) {
        closeStream();
    }
    m_failures = 0;
    m_delayMs = m_timing.restartMinMs;
    open();
}

void CaptureSupervisor::stop()
{
    m_running = false;
    for (QTimer *timer : {&m_initialTimer, &m_stallTimer, &m_settleTimer, &m_restartTimer}) timer->stop();
    closeStream();
    forgetPicture();
}

void CaptureSupervisor::open()
{
    if (!m_running) return;
    ++m_generation;
    ++m_opened;
    m_gotFrame = false;
    m_streamFrame = false;
    m_streamSeen = false;
    m_loggedSnapshotPath = false;
    m_opening.start();
    m_silence.restart();
    m_stream = m_factory();
    if (!m_showsCursor) m_stream->setShowsCursor(false); // the supervisor is the one place that knows the mode; a new stream is told before it opens
    const quint64 generation = m_generation;
    ScreenStream::Events events;
    events.frame = [this, generation](CVPixelBufferRef image, const FrameSource::Geometry &geometry) {
        if (generation == m_generation) gotFrame(image, geometry);
    };
    events.alive = [this, generation] { alive(generation); };
    events.stopped = [this, generation](const QString &reason, bool permissionDenied) { streamStopped(generation, reason, permissionDenied); };
    m_initialTimer.start(m_timing.initialFrameMs); // explicit: armQuiet() may have changed the interval
    m_stallTimer.start();
    m_stream->start(m_frameRate, std::move(events));
}

void CaptureSupervisor::closeStream()
{
    m_initialTimer.stop();
    m_stallTimer.stop();
    ++m_generation; // whatever the old stream still reports is stale
    if (m_stream) {
        m_stream->stop();
        // The stream may be inside its own callback right now: it is destroyed from the event loop, not from here.
        std::shared_ptr<ScreenStream> old(std::move(m_stream));
        QTimer::singleShot(0, this, [old] {});
    }
}

void CaptureSupervisor::restartNow(const QString &reason)
{
    if (!m_running) return;
    qInfo().noquote() << "Screen capture restarts:" << reason;
    m_restartTimer.stop(); // a pending restart would close the stream opened below
    closeStream();
    forgetPicture(); // the screen may have another size now
    open();
}

void CaptureSupervisor::alive(quint64 generation)
{
    if (generation != m_generation) return;
    if (!m_streamSeen) {
        m_streamSeen = true;
        qInfo() << "Screen capture: first stream sample after" << m_opening.elapsed() << "ms" << (m_loggedSnapshotPath ? "(snapshots had fed the screen until then)" : "");
    }
    m_silence.restart();
    m_failures = 0;
    m_delayMs = m_timing.restartMinMs;
    m_lastReported.clear(); // a reason that comes back after a recovery is worth reporting again
    armQuiet(); // any stream sample is a sign of life (but a static screen sends none: snapshots prove that)
}

void CaptureSupervisor::gotFrame(CVPixelBufferRef image, const FrameSource::Geometry &geometry, bool fromSnapshot)
{
    m_gotFrame = true;
    if (fromSnapshot) {
        // A readable screen is not a dead one: a snapshot resets the silence clock (ScreenCaptureKit sends no sample at
        // all for a static screen). It is no proof that the stream lives, so the failure count and the restart pause stay.
        m_silence.restart();
        if (!m_streamSeen && !m_loggedSnapshotPath) {
            m_loggedSnapshotPath = true;
            qInfo() << "Screen capture: no stream sample yet after" << m_opening.elapsed() << "ms, the screen is fed by snapshots";
        }
    } else {
        m_streamFrame = true;
        alive(m_generation);
    }
    if (fromSnapshot && m_streamFrame && m_last) {
        // The stream's own pictures carry the cursor and the snapshot's may not (when the client draws the pointer, neither has
        // one and this only saves a second picture): once the stream has delivered one, the
        // snapshot is only the proof of life and the newest stream picture goes out again.
        armQuiet();
        resend();
        return;
    }
    armQuiet();
    keep(image, geometry);
    if (m_frame) m_frame(image, geometry);
}

void CaptureSupervisor::armQuiet()
{
    // Next snapshot when nothing (stream sample or snapshot) came for the quiet time; the first one comes after initialFrameMs.
    if (!m_running || !m_stream) return;
    // start(ms) would change the timer's interval for good; the interval is always set explicitly.
    m_initialTimer.setInterval(m_gotFrame || m_streamSeen ? quietMs() : m_timing.initialFrameMs);
    m_initialTimer.start();
}

int CaptureSupervisor::quietMs() const
{
    return std::max(m_timing.initialFrameMs, m_timing.stallMs / 3);
}

void CaptureSupervisor::takeSnapshot(quint64 generation)
{
    if (!m_running || !m_stream || generation != m_generation) return;
    m_stream->snapshot([this, generation](CVPixelBufferRef image, const FrameSource::Geometry &geometry) {
        if (generation != m_generation || !m_running) return;
        if (!image) {
            m_initialTimer.start(m_timing.initialFrameMs); // try again; the screen may be asleep for now
            return;
        }
        gotFrame(image, geometry, true);
    });
}

void CaptureSupervisor::setShowsCursor(bool shows)
{
    if (m_showsCursor == shows) return;
    m_showsCursor = shows;
    if (m_stream) m_stream->setShowsCursor(shows);
    forgetPicture();
}

void CaptureSupervisor::resend()
{
    if (!m_running) return;
    if (m_last) {
        // The callback may stop() us, which releases m_last: work on a copy of our own.
        CVPixelBufferRef image = CVPixelBufferRetain(m_last);
        const FrameSource::Geometry geometry = m_lastGeometry;
        const FrameSource::Frame frame = m_frame;
        if (frame) frame(image, geometry);
        CVPixelBufferRelease(image);
    } else if (m_stream) {
        takeSnapshot(m_generation);
    }
}

void CaptureSupervisor::displayChanged()
{
    if (m_running) m_settleTimer.start(); // restarts the countdown: a burst of changes is one restart
}

void CaptureSupervisor::checkStall()
{
    if (!m_stream || m_silence.elapsed() < m_timing.stallMs) return;
    qWarning() << "Screen capture sent nothing for" << m_silence.elapsed() << "ms";
    scheduleRestart(QStringLiteral("screen capture went silent"));
}

void CaptureSupervisor::streamStopped(quint64 generation, const QString &reason, bool permissionDenied)
{
    if (generation != m_generation || !m_running) return;
    if (permissionDenied) {
        report(FrameSource::Failure::Kind::PermissionDenied, reason);
        stop();
        return;
    }
    scheduleRestart(reason);
}

void CaptureSupervisor::scheduleRestart(const QString &reason)
{
    closeStream();
    if (++m_failures > m_timing.maxFailures) {
        report(FrameSource::Failure::Kind::Fatal, QStringLiteral("screen capture keeps failing: %1").arg(reason));
        stop();
        return;
    }
    report(FrameSource::Failure::Kind::Transient, reason);
    m_restartTimer.start(m_delayMs);
    m_delayMs = std::min(m_delayMs * 2, m_timing.restartMaxMs);
}

void CaptureSupervisor::report(FrameSource::Failure::Kind kind, const QString &reason)
{
    if (kind == FrameSource::Failure::Kind::Transient) {
        if (reason == m_lastReported) return; // once per distinct reason
        m_lastReported = reason;
    }
    if (m_failed) m_failed({kind, reason});
}

void CaptureSupervisor::keep(CVPixelBufferRef image, const FrameSource::Geometry &geometry)
{
    CVPixelBufferRetain(image);
    if (m_last) CVPixelBufferRelease(m_last);
    m_last = image;
    m_lastGeometry = geometry;
}

void CaptureSupervisor::forgetPicture()
{
    if (m_last) CVPixelBufferRelease(m_last);
    m_last = nullptr;
}
}
