// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include <unistd.h>

#include "ConsoleWorkerEndpoint.h"
#include "LocalPair.h"
#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"
#include "MacWorker.h"
#include "TestPatternSource.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;

namespace
{
/** A 2x ("Retina") screen at (100, 50): 640x480 pixels shown as 320x240 points. */
class ScaledSource : public FrameSource
{
public:
    void start(int frameRate, Frame frame, Failed failed) override
    {
        m_pattern.start(
            frameRate,
            [frame](CVPixelBufferRef image, const Geometry &geometry) {
                frame(image, Geometry{geometry.pixels, QRect(100, 50, 320, 240), QStringLiteral("Scaled")});
            },
            std::move(failed));
    }
    void stop() override { m_pattern.stop(); }

private:
    TestPatternSource m_pattern{QSize(640, 480)};
};

struct InputLog {
    QList<QPointF> positions;
    int releases = 0;
};

class FakeInput : public InputSink
{
public:
    explicit FakeInput(InputLog &log)
        : m_log(log)
    {
    }
    void inject(const Wire::Input &, const QPointF &position) override { m_log.positions.append(position); }
    void releaseAll() override { ++m_log.releases; }

private:
    InputLog &m_log;
};

struct Rig {
    QTemporaryDir directory;
    InputLog input;
    QLocalSocket broker;
    Wire::Deframer deframer;
    QList<Wire::Record> records;
    std::unique_ptr<MacWorker> worker;

    Rig()
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<ScaledSource>(), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        worker->start(pair.client, 501);
    }
    void pump()
    {
        deframer.feed(broker.readAll());
        while (const auto record = deframer.next()) records.append(*record);
    }
    bool saw(Wire::Kind kind)
    {
        pump();
        return std::any_of(records.cbegin(), records.cend(), [kind](const auto &record) { return record.kind == kind; });
    }
    std::optional<VideoFrame> lastFrame()
    {
        pump();
        for (auto it = records.crbegin(); it != records.crend(); ++it) {
            if (const auto frame = Wire::videoFrame(*it)) return frame;
        }
        return std::nullopt;
    }
};
}

class MacWorkerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void greetsThenDescribesThenSendsPictures()
    {
        Rig rig;
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        for (const auto &record : rig.records) {
            if (record.kind == Wire::Kind::Ready) break;
            QVERIFY(!Wire::outputs(record));
        }
        const auto hello = Wire::hello(rig.records.first());
        QVERIFY(hello);
        QCOMPARE(hello->sessionId, QStringLiteral("console-501"));
        QCOMPARE(hello->uid, 501u);
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(rig.lastFrame()->size, QSize(640, 480));
        QCOMPARE(rig.lastFrame()->monitors.size(), 1);
        QCOMPARE(rig.lastFrame()->monitors.first().geometry, QRect(0, 0, 640, 480));
        bool described = false;
        for (const auto &record : rig.records) {
            if (const auto outputs = Wire::outputs(record)) {
                described = true;
                QCOMPARE(outputs->monitors.first().scale, 2.0);
                QCOMPARE(outputs->compositorOrigin, QPoint(100, 50));
            }
        }
        QVERIFY(described);
    }

    // The real broker side: it drops a worker that sends anything but capabilities and reports before Ready.
    void theBrokersEndpointAcceptsIt()
    {
        QTemporaryDir directory;
        const quint32 uid = quint32(::getuid());
        ConsoleWorkerEndpoint endpoint;
        QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
        QSignalSpy frames(&endpoint, &ConsoleWorkerEndpoint::frameReceived);
        QSignalSpy outputs(&endpoint, &ConsoleWorkerEndpoint::outputsReceived);
        const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, MacConsoleSeat::sessionId(uid), uid};
        QVERIFY(endpoint.expect(QStringLiteral("launchd-1"), target, MacWorkerGate::helloToken()));
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(endpoint.adopt(pair.server));
        InputLog input;
        MacWorker worker(std::make_unique<ScaledSource>(), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        QVERIFY(worker.start(pair.client, uid));
        QTRY_VERIFY(frames.size() > 0);
        QVERIFY(endpoint.ready());
        QCOMPARE(outputs.size(), 1);
        QCOMPARE(errors.size(), 0);
    }

    void followsTheEncoderConfigOnlyForTheActiveGeneration()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        Wire::EncoderConfig config;
        config.generation = 7;
        config.codec = VideoCodec::Hevc;
        rig.broker.write(Wire::frame(config)); // no controller yet: ignored
        rig.broker.write(Wire::frame(Wire::ControlState{7, true}));
        QTest::qWait(200);
        QCOMPARE(*rig.lastFrame()->codec, VideoCodec::Avc420);
        rig.broker.write(Wire::frame(config));
        QTRY_COMPARE(*rig.lastFrame()->codec, VideoCodec::Hevc);
    }

    void inputIsMappedToPointsAndNeedsControl()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        Wire::Input input;
        input.type = Wire::Input::Type::Mouse;
        input.eventType = QEvent::MouseMove;
        input.position = QPointF(200, 100);
        rig.broker.write(Wire::frame(input)); // nobody has control
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        rig.broker.write(Wire::frame(input));
        QTRY_COMPARE(rig.input.positions.size(), 1);
        QCOMPARE(rig.input.positions.first(), QPointF(200, 100)); // (100, 50) + (200, 100) / 2
        const int before = rig.input.releases;
        rig.broker.write(Wire::frame(Wire::ControlState{2, false}));
        QTRY_COMPARE(rig.input.releases, before + 1);
    }

    void featuresItDoesNotHaveDoNotEndIt()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::TopologyQuery));
        rig.broker.write(Wire::frame(Wire::Media{true, false}));
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        const qsizetype seen = rig.records.size();
        QTRY_VERIFY((rig.pump(), rig.records.size() > seen + 5));
        QCOMPARE(finished.size(), 0);
    }

    void stopAndALostBrokerEndIt()
    {
        {
            Rig rig;
            QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
            rig.broker.write(Wire::frame(Wire::Kind::Stop));
            QTRY_COMPARE(finished.size(), 1);
            QCOMPARE(finished.first().first().toInt(), 0);
        }
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.abort();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
    }
};

QTEST_GUILESS_MAIN(MacWorkerTest)
#include "MacWorkerTest.moc"
