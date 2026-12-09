// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QObject>
#include <QPointF>
#include <QTimer>

#include <memory>
#include <optional>

#include "ConsoleWorkerOutbox.h"
#include "ConsoleWorkerWire.h"
#include "FrameSource.h"
#include "InputSink.h"
#include "VtEncoder.h"

namespace KRdp
{
/**
 * The capture worker of a Mac desktop: the broker protocol of ConsoleWorkerWire over a connection that is already
 * established (BrokerLink), one screen from a FrameSource through a VtEncoder, input to an InputSink. Records for
 * features this worker does not have (clipboard, sound, devices, monitor changes) are ignored.
 */
class MacWorker : public QObject
{
    Q_OBJECT
public:
    MacWorker(std::unique_ptr<FrameSource> source, std::unique_ptr<InputSink> input, const ConsoleWorkerWire::EncoderCaps &caps,
              QObject *parent = nullptr);
    ~MacWorker() override;

    /** Takes over \a socketDescriptor and greets the broker as \a uid's desktop. False when it cannot be used. */
    bool start(qintptr socketDescriptor, quint32 uid);

Q_SIGNALS:
    /** The worker is done: 0 when the broker asked it to stop. The process exits and launchd starts a new one. */
    void finished(int exitCode);

private:
    void readBroker();
    void handle(const ConsoleWorkerWire::Record &record);
    void applyConfig(const ConsoleWorkerWire::EncoderConfig &config);
    void resetConfig();
    void capture(CVPixelBufferRef image, const FrameSource::Geometry &geometry);
    bool openEncoder(const FrameSource::Geometry &geometry);
    void send(const QByteArray &record);
    QPointF globalPoint(const QPointF &pixels) const;
    void finish(int exitCode);

    std::unique_ptr<FrameSource> m_source;
    std::unique_ptr<InputSink> m_input;
    ConsoleWorkerWire::EncoderCaps m_caps;
    QLocalSocket m_socket;
    ConsoleWorkerWire::Deframer m_deframer;
    ConsoleWorkerOutbox m_outbox;
    QTimer m_heartbeat;
    QElapsedTimer m_clock;
    VtEncoder m_encoder;
    quint64 m_encoderEpoch = 0; // frames of a closed encoder are dropped
    FrameSource::Geometry m_geometry;
    std::optional<ConsoleWorkerWire::Outputs> m_pendingOutputs;
    ConsoleWorkerWire::ControlState m_control;
    VideoCodec m_codec = VideoCodec::Avc420;
    int m_frameRate = 60;
    quint8 m_quality = 80;
    bool m_lostFrameLogged = false; // one log line per worker, a keyframe request each time
    bool m_finished = false;
};
}
