// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "DeliveryStats.h"
#include "krdp_export.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <memory>

namespace KRdp
{
/** Host audio as 44.1 kHz stereo PCM; take() is called by the RDP session thread. */
class AudioPlaybackSource
{
public:
    virtual ~AudioPlaybackSource() = default;
    virtual bool start(const QString &targetSink) = 0;
    /** Capture a session-private sink so the host's speakers stay silent. */
    virtual bool startIsolated(const QString &id) = 0;
    virtual QByteArray take() = 0;
    virtual void setCounters(std::shared_ptr<Stats::AudioFlowCounters> counters) = 0;
};

/** The client's microphone, published as a host recording source. */
class MicrophoneSink
{
public:
    /** Starting until the host has set the source up, then Ready; Failed when it could not. */
    enum class State { Stopped, Starting, Ready, Failed };
    virtual ~MicrophoneSink() = default;
    /** Publishes the source under \a id and returns without waiting for Ready. True also when already started. */
    virtual bool start(const QString &id) = 0;
    /** Any thread. */
    virtual State state() const = 0;
    /** A host application is recording from the source. Any thread. */
    virtual bool consumerActive() const = 0;
    /**
     * 48 kHz stereo signed 16-bit little-endian PCM. Any thread; ignored until started. The queue is bounded
     * (about half a second): when it is full the oldest audio is dropped.
     */
    virtual void write(const QByteArray &pcm) = 0;
};

/** The client's camera, published as a host video source. */
class CameraSink
{
public:
    virtual ~CameraSink() = default;
    /**
     * Publishes a source of \a width x \a height; true also when already started. False for a zero size or when
     * \a loopbackDevice cannot be used, in which case error() says why.
     */
    virtual bool start(const QString &id, uint32_t width, uint32_t height, uint32_t fps, const QString &loopbackDevice = {}) = 0;
    /**
     * Decode outside the real-time callback and retain only the newest frame, to keep latency bounded. A picture
     * that does not decode, or has another size than start() was given, is dropped.
     */
    virtual void writeMjpeg(const QByteArray &jpeg) = 0;
    /**
     * A local application has linked this source, or reads the loopback device. The RDP session thread consumes
     * this flag.
     */
    virtual bool captureRequested() const = 0;
    /** The source exists on the host. Any thread. */
    virtual bool ready() const = 0;
    /** Startup or producer failure, read by the session thread. */
    virtual QString error() const = 0;
    /** A host application is using the camera now. */
    virtual bool consumerActive() const = 0;
};

namespace Platform
{
// The factories never return null: a platform without a feature returns an endpoint whose start() fails.
KRDP_EXPORT std::unique_ptr<AudioPlaybackSource> createAudioPlaybackSource();
/**
 * Stops and destroys \a source (null is fine) off the calling thread. Accepts only sources
 * from createAudioPlaybackSource().
 */
KRDP_EXPORT void stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource> source);
KRDP_EXPORT bool waitForAudioStops(int msecs);
KRDP_EXPORT std::unique_ptr<MicrophoneSink> createMicrophoneSink();
KRDP_EXPORT std::unique_ptr<CameraSink> createCameraSink();
}
}
