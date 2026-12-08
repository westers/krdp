// SPDX-FileCopyrightText: 2023 Aleix Pol Gonzalez <aleix.pol_gonzalez@mercedes-benz.com>
//
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include "AbstractSession.h"

#include <algorithm>
#include <memory>

#include <QSet>

#include "krdp_logging.h"

namespace KRdp
{

class KRDP_NO_EXPORT AbstractSession::Private
{
public:
    std::optional<int> activeStream;
    std::optional<VirtualMonitor> virtualMonitor;
    bool started = false;
    bool enabled = false;
    bool externalStreamActive = false;
    QSize size;
    QSize logicalSize;
    std::optional<quint32> frameRate = 60;
    std::optional<quint8> quality;
    QSet<QObject *> enableRequests;
    int monitorIndex = 0;
    VideoCodec codec = VideoCodec::Avc420;
    bool chromaEnabled = true;
    ChromaPolicy chromaPolicy;
    std::optional<CodecPolicy::EncoderSettings> encoderSettings;
    std::optional<bool> runningHardware; ///< the backend the running encoder reported
};

AbstractSession::AbstractSession()
    : QObject()
    , d(std::make_unique<Private>())
{
}

AbstractSession::~AbstractSession() = default;

QSize AbstractSession::logicalSize() const
{
    return d->logicalSize;
}

bool AbstractSession::streamingRequested() const
{
    return d->enabled;
}

int AbstractSession::activeStream() const
{
    return d->activeStream.value_or(-1);
}

std::optional<VirtualMonitor> AbstractSession::virtualMonitor() const
{
    return d->virtualMonitor;
}

void AbstractSession::setActiveStream(int stream)
{
    Q_ASSERT(!d->virtualMonitor);
    d->activeStream = stream;
}

void AbstractSession::setVirtualMonitor(const VirtualMonitor &virtualMonitor)
{
    Q_ASSERT(!d->activeStream.has_value());
    d->virtualMonitor = virtualMonitor;
}

void AbstractSession::setVideoQuality(quint8 quality)
{
    const bool changed = d->quality != quality;
    d->quality = quality;
    if (hasEncoder()) {
        applyVideoQuality(quality, changed);
    }
}

void AbstractSession::setVideoCodec(VideoCodec codec)
{
    const bool changed = d->codec != codec;
    d->codec = codec;
    if (hasEncoder()) {
        applyVideoCodec(codec, changed);
    }
}

VideoCodec AbstractSession::videoCodec() const
{
    return d->codec;
}

void AbstractSession::setEncoderSettings(const CodecPolicy::EncoderSettings &settings)
{
    // Only a backend other than the one really running needs a restart (after KPipeWire's own
    // H.264 fallback the policy follows the running backend, which must not restart it).
    const bool backendChanged = d->runningHardware && *d->runningHardware != settings.hardware;
    d->encoderSettings = settings;
    if (hasEncoder()) {
        applyEncoderSettings(settings, backendChanged);
    }
}

std::optional<bool> AbstractSession::encoderHardware() const
{
    if (!d->encoderSettings) {
        return std::nullopt;
    }
    return d->encoderSettings->hardware;
}

void AbstractSession::setChromaEnabled(bool enabled)
{
    d->chromaEnabled = enabled;
    if (hasEncoder()) {
        applyChromaEnabled(enabled);
    }
}

void AbstractSession::setChromaPolicy(const ChromaPolicy &policy)
{
    d->chromaPolicy = policy;
    if (hasEncoder()) {
        applyChromaPolicy(policy);
    }
}

void AbstractSession::encoderReconfigured()
{
}

void AbstractSession::restartStreamForCodecChange()
{
    qCDebug(KRDP) << "This session type cannot restart its stream; the codec change applies to its next start";
}

void AbstractSession::refreshDisplayConfiguration()
{
}

void AbstractSession::sendGlobalEvent(const std::shared_ptr<QEvent> &event)
{
    sendEvent(event);
}

void AbstractSession::setMonitorIndex(int index)
{
    d->monitorIndex = index;
}

int AbstractSession::monitorIndex() const
{
    return d->monitorIndex;
}

QRect AbstractSession::outputGeometry() const
{
    return QRect(QPoint(0, 0), logicalSize());
}

QPointF AbstractSession::mapToGlobal(const QPointF &local) const
{
    const QPoint origin = outputGeometry().topLeft();
    const QSize pixels = pixelSize();
    const QSize logical = logicalSize();
    if (pixels.isEmpty() || logical.isEmpty()) {
        return local + origin;
    }
    // The last pixel of the capture is the last logical unit of the output,
    // which is why both spans are one less than the size.
    const auto inputWidth = std::max(1, pixels.width() - 1);
    const auto inputHeight = std::max(1, pixels.height() - 1);
    const auto logicalWidth = std::max(1, logical.width() - 1);
    const auto logicalHeight = std::max(1, logical.height() - 1);
    const auto normalizedX = std::clamp(local.x() / double(inputWidth), 0.0, 1.0);
    const auto normalizedY = std::clamp(local.y() / double(inputHeight), 0.0, 1.0);
    return QPointF{normalizedX * logicalWidth + origin.x(), normalizedY * logicalHeight + origin.y()};
}

void AbstractSession::requestKeyFrame()
{
    qCDebug(KRDP) << "Keyframe requested but this session type cannot obtain one; waiting for the next organic keyframe";
}

bool AbstractSession::streamActive() const
{
    return d->externalStreamActive || encoderActive();
}

void AbstractSession::setStreamingEnabled(bool enable)
{
    d->enabled = enable;

    if (enable && !d->started) {
        start();
        return;
    }

    if (hasEncoder()) {
        if (enable && d->started) {
            resumeStreaming();
        } else {
            stopEncoder();
        }
    }
}

void AbstractSession::resumeStreaming()
{
    startEncoder();
}

void AbstractSession::setVideoFrameRate(quint32 framerate)
{
    const bool changed = d->frameRate != framerate;
    d->frameRate = framerate;
    if (hasEncoder()) {
        applyVideoFrameRate(framerate, changed);
    }
}

void AbstractSession::setSize(QSize size)
{
    d->size = size;
}

void AbstractSession::setLogicalSize(QSize size)
{
    d->logicalSize = size;
}

QSize AbstractSession::pixelSize() const
{
    return d->size;
}

// The protected spelling subclasses already use; one implementation, above.
QSize AbstractSession::size() const
{
    return pixelSize();
}

void AbstractSession::setStarted(bool s)
{
    d->started = s;
    if (s) {
        if (d->enabled && hasEncoder()) {
            startEncoder();
        }
        Q_EMIT started();
    }
}

std::optional<quint32> AbstractSession::requestedFrameRate() const
{
    return d->frameRate;
}

std::optional<quint8> AbstractSession::requestedQuality() const
{
    return d->quality;
}

bool AbstractSession::chromaEnabled() const
{
    return d->chromaEnabled;
}

ChromaPolicy AbstractSession::chromaPolicy() const
{
    return d->chromaPolicy;
}

std::optional<CodecPolicy::EncoderSettings> AbstractSession::requestedEncoderSettings() const
{
    return d->encoderSettings;
}

void AbstractSession::setRunningHardware(bool hardware)
{
    d->runningHardware = hardware;
}

bool AbstractSession::hasEncoder() const
{
    return false;
}

bool AbstractSession::encoderActive() const
{
    return false;
}

void AbstractSession::startEncoder()
{
}

void AbstractSession::stopEncoder()
{
}

void AbstractSession::applyVideoQuality(quint8, bool)
{
}

void AbstractSession::applyVideoFrameRate(quint32, bool)
{
}

void AbstractSession::applyVideoCodec(VideoCodec, bool)
{
}

void AbstractSession::applyEncoderSettings(const CodecPolicy::EncoderSettings &, bool)
{
}

void AbstractSession::applyChromaEnabled(bool)
{
}

void AbstractSession::applyChromaPolicy(const ChromaPolicy &)
{
}

void AbstractSession::setExternalStreamActive(bool active)
{
    if (d->externalStreamActive == active) {
        return;
    }
    d->externalStreamActive = active;
    Q_EMIT streamActiveChanged(active);
}

void AbstractSession::requestStreamingEnable(QObject *requester)
{
    d->enableRequests.insert(requester);
    connect(requester, &QObject::destroyed, this, &AbstractSession::requestStreamingDisable);
    setStreamingEnabled(true);
}

void AbstractSession::requestStreamingDisable(QObject *requester)
{
    if (!d->enableRequests.contains(requester)) {
        return;
    }
    disconnect(requester, &QObject::destroyed, this, &AbstractSession::requestStreamingDisable);
    d->enableRequests.remove(requester);
    if (d->enableRequests.size() == 0) {
        setStreamingEnabled(false);
    }
}

}
