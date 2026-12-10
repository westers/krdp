// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacWorker.h"

#include <QDebug>

#include <unistd.h>

#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"

namespace KRdp
{
namespace
{
/** The broker's queue limit for video: past this the newest frame is dropped and a keyframe follows. */
constexpr qint64 MaxVideoBacklogBytes = 8 * 1024 * 1024;
}

MacWorker::MacWorker(std::unique_ptr<FrameSource> source, std::unique_ptr<InputSink> input, const ConsoleWorkerWire::EncoderCaps &caps, QObject *parent)
    : QObject(parent)
    , m_source(std::move(source))
    , m_input(std::move(input))
    , m_caps(caps)
    , m_outbox([this](const QByteArray &record) { send(record); })
    , m_encoder(std::make_unique<VtEncoder>())
{
    m_heartbeat.setInterval(ConsoleWorkerWire::HeartbeatIntervalMs);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] { m_outbox.heartbeat(); });
    connect(&m_socket, &QLocalSocket::readyRead, this, &MacWorker::readBroker);
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] { finish(1); });
}

MacWorker::~MacWorker()
{
    m_source->stop();
    m_encoder->close();
    m_socket.disconnect(this);
}

bool MacWorker::start(qintptr socketDescriptor, quint32 uid)
{
    if (!m_socket.setSocketDescriptor(socketDescriptor)) {
        ::close(int(socketDescriptor));
        return false;
    }
    m_clock.start();
    m_outbox.hello({MacConsoleSeat::sessionId(uid), uid, MacWorkerGate::helloToken()});
    m_outbox.caps(m_caps);
    m_heartbeat.start();
    m_source->start(
        m_frameRate,
        [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
        [](const FrameSource::Failure &failure) { qWarning().noquote() << "Screen capture:" << failure.reason; });
    return true;
}

void MacWorker::send(const QByteArray &record)
{
    if (m_socket.state() == QLocalSocket::ConnectedState) {
        m_socket.write(record);
    }
}

bool MacWorker::openEncoder(const FrameSource::Geometry &geometry)
{
    const quint64 epoch = ++m_encoderEpoch;
    const VideoCodec codec = m_codec;
    const QSize size = geometry.pixels;
    QString error;
    const bool opened = m_encoder->open(
        {size, m_frameRate, m_quality, codec},
        [this, epoch, codec, size](const QByteArray &data, bool keyFrame) {
            QMetaObject::invokeMethod(
                this,
                [this, epoch, codec, size, data, keyFrame] {
                    if (epoch != m_encoderEpoch || m_finished) return;
                    if (data.isEmpty()) {
                        pictureLost("lost a picture");
                        return;
                    }
                    m_lostPictures = 0;
                    m_reopened = false;
                    m_outbox.ready(); // the first encoded picture confirms capture
                    // The broker drops a worker that describes its screens before Ready.
                    if (m_pendingOutputs) {
                        send(ConsoleWorkerWire::frame(*std::exchange(m_pendingOutputs, std::nullopt)));
                    }
                    VideoFrame frame;
                    frame.size = size;
                    frame.data = data;
                    frame.isKeyFrame = keyFrame;
                    frame.codec = codec;
                    // RDPGFX monitor rectangles describe encoded pixels, not the screen's points.
                    frame.monitors = {{QRect(QPoint(0, 0), size), true}};
                    send(ConsoleWorkerWire::frame(frame));
                },
                Qt::QueuedConnection);
        },
        &error);
    if (!opened) {
        send(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error,
                                      QByteArray(ConsoleWorkerWire::EncoderFailedError.data()) + ": " + error.toUtf8()));
        return false;
    }
    m_outbox.report({ConsoleWorkerWire::EncoderReport::Event::Backend, codec, true});
    return true;
}

void MacWorker::capture(CVPixelBufferRef image, const FrameSource::Geometry &geometry)
{
    if (m_finished) return;
    const bool changed = geometry != m_geometry;
    if (changed) {
        m_geometry = geometry;
        ConsoleWorkerWire::Outputs outputs;
        outputs.monitors.append({geometry.name, QRect(QPoint(0, 0), geometry.points.size()),
                                 geometry.points.width() ? double(geometry.pixels.width()) / geometry.points.width() : 1.0, true});
        outputs.compositorOrigin = geometry.points.topLeft();
        m_pendingOutputs = outputs; // sent with the next picture
    }
    if (!m_encoder->isOpen() || m_encoder->config().size != geometry.pixels || m_encoder->config().codec != m_codec) {
        if (!openEncoder(geometry)) {
            finish(1);
            return;
        }
    }
    if (m_socket.bytesToWrite() > MaxVideoBacklogBytes) {
        m_encoder->requestKeyFrame();
        return;
    }
    if (!m_encoder->encode(image, m_clock.nsecsElapsed() / 1000)) {
        pictureLost("refused a picture");
    }
}

/**
 * A picture was lost (the encoder refused it, or reported it lost). Later pictures reference it, so the client needs
 * a keyframe. MaxLostPictures in a row with no good picture between (about 80 ms of a 60 Hz screen, and never longer
 * than the same number of pictures) means the encoder is gone: reopen it once; if the same number are lost again, or it
 * will not open, give up so launchd restarts the worker. A good picture resets both counts.
 */
void MacWorker::pictureLost(const char *what)
{
    if (m_finished) return;
    if (!m_lostFrameLogged) qWarning() << "The video encoder" << what << "; asking for a keyframe";
    m_lostFrameLogged = true;
    m_encoder->requestKeyFrame();
    if (++m_lostPictures < MaxLostPictures) return;
    m_lostPictures = 0;
    if (m_reopened) {
        qWarning() << "The video encoder keeps failing after a reopen; ending the worker";
        finish(1);
        return;
    }
    m_reopened = true;
    qWarning() << "The video encoder keeps failing; reopening it";
    m_encoder->close();
    if (!openEncoder(m_geometry)) finish(1);
}

void MacWorker::readBroker()
{
    m_deframer.feed(m_socket.readAll());
    while (const auto record = m_deframer.next()) {
        handle(*record);
        if (m_finished) return;
    }
    if (m_deframer.overflowed() || m_deframer.takeInvalidCount() != 0) {
        qWarning() << "Invalid record from the broker (is it the paired version?)";
        finish(1);
    }
}

void MacWorker::handle(const ConsoleWorkerWire::Record &record)
{
    using ConsoleWorkerWire::Kind;
    if (record.kind == Kind::Stop) {
        finish(0);
    } else if (record.kind == Kind::RequestKeyFrame) {
        m_encoder->requestKeyFrame();
    } else if (const auto state = ConsoleWorkerWire::controlState(record)) {
        if (*state != m_control) {
            m_control = *state;
            m_input->releaseAll();
            resetConfig();
        }
    } else if (const auto config = ConsoleWorkerWire::encoderConfig(record)) {
        if (m_control.active && config->generation == m_control.generation) applyConfig(*config);
    } else if (const auto quality = ConsoleWorkerWire::videoQuality(record)) {
        if (m_control.active && quality->generation == m_control.generation) {
            m_quality = quality->quality;
            m_encoder->setQuality(m_quality);
        }
    } else if (const auto input = ConsoleWorkerWire::input(record)) {
        if (m_control.active) {
            m_input->inject(*input, globalPoint(input->position));
        }
    }
    // Everything else is a feature this worker does not have: ignored, never an error.
}

QPointF MacWorker::globalPoint(const QPointF &pixels) const
{
    // The client points at pixels of the picture; input is posted in the screen's global points.
    if (m_geometry.pixels.isEmpty()) {
        return {};
    }
    return QPointF(m_geometry.points.x() + pixels.x() * m_geometry.points.width() / m_geometry.pixels.width(),
                   m_geometry.points.y() + pixels.y() * m_geometry.points.height() / m_geometry.pixels.height());
}

void MacWorker::applyConfig(const ConsoleWorkerWire::EncoderConfig &config)
{
    const VideoCodec codec = config.codec == VideoCodec::Hevc ? VideoCodec::Hevc : VideoCodec::Avc420;
    int frameRate = qBound(1, int(config.frameRate), 60);
    if (config.settings && config.settings->maxFrameRate > 0) frameRate = qMin(frameRate, config.settings->maxFrameRate);
    if (codec != m_codec) {
        m_codec = codec; // the next picture reopens the encoder, starting with a keyframe
    }
    if (frameRate != m_frameRate) {
        m_frameRate = frameRate;
        m_encoder->setFrameRate(frameRate);
        m_source->start(
            m_frameRate,
            [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
            [](const FrameSource::Failure &failure) { qWarning().noquote() << "Screen capture:" << failure.reason; });
    }
}

void MacWorker::resetConfig()
{
    m_quality = 80;
    m_encoder->setQuality(m_quality);
    applyConfig({});
}

void MacWorker::finish(int exitCode)
{
    if (m_finished) return;
    m_finished = true;
    m_heartbeat.stop();
    m_source->stop();
    m_encoder->close();
    m_input->releaseAll();
    m_socket.disconnectFromServer();
    Q_EMIT finished(exitCode);
}
}
