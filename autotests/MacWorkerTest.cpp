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
#include "CaptureSettle.h"
#include "LoginWindowGate.h"
#include "MacConsoleSeat.h"
#include "MacCursorFeed.h"
#include "MacWorkerGate.h"
#include "MacWorker.h"
#include <functional>

#include <QSignalSpy>

#include "Permissions.h"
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

/** A gate that says Go for the greeting and the capture start (two asks), then \a later: what the console watch hears on its second bad read. */
std::function<LoginWindowGate(bool)> goTwiceThen(LoginWindowGate later)
{
    auto asked = std::make_shared<int>(0);
    return [asked, later](bool) { return ++*asked <= 2 ? LoginWindowGate::Go : later; };
}

struct InputLog {
    QList<QPointF> positions;
    int releases = 0;
    int closes = 0;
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
    void close() override { ++m_log.closes; }

private:
    InputLog &m_log;
};

/** A source the test drives: it delivers a picture only when told to, and counts what the worker asks of it. */
class ControlledSource : public FrameSource
{
public:
    int starts = 0;
    int resends = 0;
    bool stopped = false;
    Frame frame;
    Failed failed;

    void start(int, Frame newFrame, Failed newFailed) override
    {
        ++starts;
        frame = std::move(newFrame);
        failed = std::move(newFailed);
    }
    void stop() override { stopped = true; }
    void resend() override { ++resends; }
    void setShowsCursor(bool shows) override
    {
        showsCursor.append(shows);
        startsWhenSet.append(starts);
    }
    QList<bool> showsCursor; ///< every setShowsCursor() call
    QList<int> startsWhenSet; ///< how many times start() had run at each of those calls
    void deliver(int width = 640, int height = 480, QRect points = QRect(100, 50, 320, 240))
    {
        const void *keys[] = {kCVPixelBufferIOSurfacePropertiesKey};
        CFDictionaryRef empty = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const void *values[] = {empty};
        CFDictionaryRef attributes = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CVPixelBufferRef buffer = nullptr;
        CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attributes, &buffer);
        CFRelease(attributes);
        CFRelease(empty);
        frame(buffer, Geometry{QSize(width, height), points, QStringLiteral("Controlled")});
        CVPixelBufferRelease(buffer);
    }
};

class FakePermissions : public Permissions
{
public:
    PermissionState state{true, true};
    PermissionState check() const override { return state; }
    void request(PermissionKind) override {}
};

/** An encoder that fails, loses pictures or refuses to reopen on demand. */
class FakeEncoder : public VtEncoder
{
public:
    int failEncodes = 0; ///< the next N encode() calls return false
    int lostPictures = 0; ///< the next N encode() calls succeed and report a lost picture
    bool alwaysFail = false;
    bool alwaysLose = false;
    bool reopenFails = false; ///< every open after the first is refused
    int opens = 0;
    int keyFrames = 0;
    int encodes = 0;

    bool open(const Config &config, Output output, QString *error) override
    {
        ++opens;
        if (reopenFails && opens > 1) {
            if (error) *error = QStringLiteral("fake refusal");
            return false;
        }
        m_config = config;
        m_fakeOutput = std::move(output);
        m_opened = true;
        return true;
    }
    void close() override
    {
        m_opened = false;
        m_fakeOutput = {};
    }
    bool isOpen() const override { return m_opened; }
    bool encode(CVPixelBufferRef, qint64) override
    {
        ++encodes;
        if (alwaysFail || failEncodes > 0) {
            if (failEncodes > 0) --failEncodes;
            return false;
        }
        if (alwaysLose || lostPictures > 0) {
            if (lostPictures > 0) --lostPictures;
            m_fakeOutput({}, false);
            return true;
        }
        m_fakeOutput(QByteArray("\0\0\0\1\x65picture", 12), true);
        return true;
    }
    void requestKeyFrame() override { ++keyFrames; }
    void setQuality(quint8) override {}
    void setFrameRate(int) override {}

private:
    Output m_fakeOutput;
    bool m_opened = false;
};

/** A cursor reader the test drives. */
class FakeCursorReader : public MacCursor::CursorReader
{
public:
    QString name() const override { return QStringLiteral("fake"); }
    std::optional<quint64> changeCounter() override { return counter; }
    std::optional<bool> visible() override { return shown; }
    std::optional<MacCursor::RawCursor> read() override
    {
        if (!works) return std::nullopt;
        MacCursor::RawCursor cursor;
        cursor.size = QSize(4, 4);
        cursor.rowBytes = 16;
        cursor.bytes = QByteArray(64, '\x40');
        cursor.hotspot = QPoint(1, 1);
        cursor.format = {MacCursor::PixelFormat::Order::Rgba, false};
        return cursor;
    }
    bool works = true;
    bool shown = true;
    quint64 counter = 1;
};

struct Rig {
    QTemporaryDir directory;
    InputLog input;
    QLocalSocket broker;
    Wire::Deframer deframer;
    QList<Wire::Record> records;
    std::unique_ptr<MacWorker> worker;

    explicit Rig(std::unique_ptr<VtEncoder> encoder = {}, std::unique_ptr<FrameSource> source = {}, std::shared_ptr<Permissions> permissions = {}, std::function<void(MacWorker &)> beforeStart = {}, quint32 uid = 501)
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        if (!source) source = std::make_unique<ScaledSource>();
        worker = std::make_unique<MacWorker>(std::move(source), std::make_unique<FakeInput>(input), Wire::EncoderCaps{});
        if (encoder) worker->setEncoder(std::move(encoder));
        if (permissions) worker->setPermissions(std::move(permissions));
        if (beforeStart) beforeStart(*worker); // attach signal spies here: start() can emit finished() before the constructor returns
        worker->start(pair.client, uid);
    }
    std::optional<QByteArray> errorPayload()
    {
        pump();
        for (const auto &record : records) {
            if (record.kind == Wire::Kind::Error) return record.payload;
        }
        return std::nullopt;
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

QList<Wire::CursorShape> cursorShapes(Rig &rig)
{
    rig.pump();
    QList<Wire::CursorShape> shapes;
    for (const auto &record : rig.records) {
        if (const auto cursor = Wire::cursorShape(record)) shapes.append(*cursor);
    }
    return shapes;
}
}

class MacWorkerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aBrokerThatClosesBeforeSayingAnythingIsReportedAsARefusal()
    {
        bool spoke = true;
        int code = -1;
        FinishReason reason = FinishReason::Requested;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            QObject::connect(&worker, &MacWorker::finished, &worker, [&](int exitCode) {
                code = exitCode;
                spoke = worker.brokerSpoke();
                reason = worker.finishReason();
            });
        });
        rig.broker.disconnectFromServer();
        QTRY_COMPARE(code, 1);
        QVERIFY(!spoke);
        QCOMPARE(reason, FinishReason::BrokerRefused);
        QVERIFY(retryAfterFinish(reason));
    }

    void aBrokerThatSpokeIsRemembered()
    {
        Rig rig;
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        QVERIFY(!rig.worker->brokerSpoke());
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        rig.broker.flush();
        QTRY_VERIFY(rig.worker->brokerSpoke());
    }

    void aBrokerThatLeavesAfterSpeakingIsNotARefusal()
    {
        FinishReason reason = FinishReason::Requested;
        bool done = false;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            QObject::connect(&worker, &MacWorker::finished, &worker, [&](int) {
                reason = worker.finishReason();
                done = true;
            });
        });
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        rig.broker.flush();
        QTRY_VERIFY(rig.worker->brokerSpoke());
        rig.broker.disconnectFromServer();
        QTRY_VERIFY(done);
        QCOMPARE(reason, FinishReason::BrokerLost);
        QVERIFY(!retryAfterFinish(reason));
    }

    void aMissingPermissionEndsTheWorkerAndIsNotRetried()
    {
        FinishReason reason = FinishReason::Requested;
        bool done = false;
        auto permissions = std::make_shared<FakePermissions>();
        permissions->state = PermissionState{false, true};
        Rig rig({}, {}, permissions, [&](MacWorker &worker) {
            QObject::connect(&worker, &MacWorker::finished, &worker, [&](int) {
                reason = worker.finishReason();
                done = true;
            });
        });
        QTRY_VERIFY(done);
        QCOMPARE(reason, FinishReason::PermissionMissing);
        QVERIFY(!retryAfterFinish(reason));
    }

    void captureDoesNotStartUntilTheBrokerSpokeOrTheGraceHasPassed()
    {
        // The broker refuses at once: with a grace period no capture starts for a refused try.
        bool done = false;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            worker.setBrokerGraceMs(2000);
            QObject::connect(&worker, &MacWorker::finished, &worker, [&](int) { done = true; });
        });
        QTest::qWait(100);
        QVERIFY(!rig.saw(Wire::Kind::Ready)); // nothing was captured or confirmed yet
        rig.broker.disconnectFromServer();
        QTRY_VERIFY(done);
        QVERIFY(!rig.saw(Wire::Kind::Ready));
        QCOMPARE(rig.worker->finishReason(), FinishReason::BrokerRefused);
    }

    void captureStartsAtOnceWhenTheBrokerSpeaksDuringTheGrace()
    {
        Rig rig({}, {}, {}, [&](MacWorker &worker) { worker.setBrokerGraceMs(5000); });
        QTest::qWait(100);
        QVERIFY(!rig.saw(Wire::Kind::Ready));
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        rig.broker.flush();
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
    }

    void captureStartsAfterTheGraceWhenTheBrokerStaysSilent()
    {
        Rig rig({}, {}, {}, [&](MacWorker &worker) { worker.setBrokerGraceMs(150); });
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
    }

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

    void theLoginWindowWorkerGreetsAsTheLoginWindow()
    {
        Rig rig({}, {}, {}, [](MacWorker &worker) { worker.setLoginWindow(true); }, 0);
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        const auto hello = Wire::hello(rig.records.first());
        QVERIFY(hello);
        QCOMPARE(hello->sessionId, QStringLiteral("console-loginwindow"));
        QCOMPARE(hello->uid, 0u);
    }

    // Review Focus 3: the first false read ends input at once; the same answer on a second read ends the worker (exit 0).
    void theLoginWindowLeavingTheConsoleEndsInputThenTheWorker()
    {
        QList<bool> reads{true, true, false, false};
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&reads] { return reads.size() > 1 ? reads.takeFirst() : reads.first(); }, 20);
            worker.setLoginWindowGate(goTwiceThen(LoginWindowGate::UserOwnsConsole)); // a user is confirmed at the second bad read: the one exit 0
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QTRY_COMPARE(finished->size(), 1);
        QCOMPARE(finished->first().first().toInt(), 0);
        QCOMPARE(rig.worker->finishReason(), FinishReason::ConsoleGate);
        QCOMPARE(rig.input.closes, 1); // once, by the first false read; the end does not close again
        QVERIFY(rig.input.releases >= 1);
    }

    // One unreadable read does not kill a healthy session: input stays off in between, then a fresh input path is opened.
    void oneBadReadThenGoodReopensInputAndTheWorkerLives()
    {
        QList<bool> reads{true, false, true};
        InputLog reopenedLog;
        int opened = 0;
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&reads] { return reads.size() > 1 ? reads.takeFirst() : reads.first(); }, 20);
            worker.setInputFactory([&]() -> std::unique_ptr<InputSink> { ++opened; return std::make_unique<FakeInput>(reopenedLog); });
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QTRY_COMPARE(opened, 1);
        QCOMPARE(rig.input.closes, 1);
        QTest::qWait(150);
        QCOMPARE(opened, 1); // not again while the answer stays good
        QCOMPARE(finished->size(), 0);
    }

    // R8-2: the first sample of a fresh login window is 960x540 for about 2 s. No client ever hears of it.
    void theLoginWindowWorkerSendsNothingUntilTheSizeHasSettled()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        Rig rig({}, std::move(source), {}, [](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setFirstPictureSettleMs(300);
        }, 0);
        QTRY_VERIFY(controlled->starts >= 1);
        controlled->deliver(960, 540, QRect(0, 0, 960, 540));
        QTest::qWait(100);
        controlled->deliver(1920, 1080, QRect(0, 0, 1920, 1080)); // the size changed before the settle time was over: the wait starts again
        QTest::qWait(200);
        QVERIFY(!rig.lastFrame()); // 300 ms have not passed since the change
        QTRY_COMPARE_WITH_TIMEOUT(controlled->resends, 1, 1000); // settled: the worker asks the source for a picture
        controlled->deliver(1920, 1080, QRect(0, 0, 1920, 1080));
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(rig.lastFrame()->size, QSize(1920, 1080));
        for (const auto &record : rig.records) {
            if (const auto outputs = Wire::outputs(record)) {
                QCOMPARE(outputs->monitors.first().geometry.size(), QSize(1920, 1080)); // 960x540 was never described
            }
        }
    }

    // A size change after the first picture still reopens the encoder and describes the new size before its first picture.
    void aSizeChangeAfterTheFirstPictureReopensTheEncoder()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        auto encoder = std::make_unique<FakeEncoder>();
        auto *fake = encoder.get();
        Rig rig(std::move(encoder), std::move(source));
        QTRY_VERIFY(controlled->starts >= 1);
        controlled->deliver(960, 540, QRect(0, 0, 960, 540));
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(rig.lastFrame()->size, QSize(960, 540));
        controlled->deliver(1920, 1080, QRect(0, 0, 1920, 1080));
        QTRY_COMPARE(fake->opens, 2);
        QTRY_COMPARE(rig.lastFrame()->size, QSize(1920, 1080));
        QVERIFY(rig.lastFrame()->isKeyFrame);
        bool described = false;
        for (const auto &record : rig.records) {
            if (const auto outputs = Wire::outputs(record); outputs && outputs->monitors.first().geometry.size() == QSize(1920, 1080)) described = true;
        }
        QVERIFY(described);
    }

    // The pure settle rule: sizes over time in, decision out.
    void theSettleRuleIsPure_data()
    {
        QTest::addColumn<bool>("hadPrevious");
        QTest::addColumn<QSize>("previous");
        QTest::addColumn<QSize>("now");
        QTest::addColumn<qint64>("heldMs");
        QTest::addColumn<int>("settleMs");
        QTest::addColumn<int>("expected");
        const int send = int(SettleDecision::Send), wait = int(SettleDecision::Wait), restart = int(SettleDecision::Restart);
        QTest::newRow("off") << false << QSize() << QSize(960, 540) << qint64(0) << 0 << send;
        QTest::newRow("first picture starts the wait") << false << QSize() << QSize(960, 540) << qint64(0) << 1500 << restart;
        QTest::newRow("same size, too early") << true << QSize(960, 540) << QSize(960, 540) << qint64(1499) << 1500 << wait;
        QTest::newRow("same size, long enough") << true << QSize(960, 540) << QSize(960, 540) << qint64(1500) << 1500 << send;
        QTest::newRow("size changed") << true << QSize(960, 540) << QSize(1920, 1080) << qint64(1400) << 1500 << restart;
    }
    void theSettleRuleIsPure()
    {
        QFETCH(bool, hadPrevious);
        QFETCH(QSize, previous);
        QFETCH(QSize, now);
        QFETCH(qint64, heldMs);
        QFETCH(int, settleMs);
        QFETCH(int, expected);
        std::optional<FrameSource::Geometry> before;
        if (hadPrevious) before = FrameSource::Geometry{previous, QRect(QPoint(0, 0), previous), QStringLiteral("D")};
        const FrameSource::Geometry current{now, QRect(QPoint(0, 0), now), QStringLiteral("D")};
        QCOMPARE(int(settleDecision(before, current, heldMs, settleMs)), expected);
    }

    // Ruling T6-3: from the first bad console read no picture goes to the broker. A good read lets pictures flow again.
    void noPictureLeavesAfterTheLoginWindowIsDoubted()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        int badReads = 0; // the next N reads say the login window left
        int reopened = 0;
        InputLog reopenedLog;
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&badReads] { return badReads > 0 ? (--badReads, false) : true; }, 500);
            worker.setInputFactory([&]() -> std::unique_ptr<InputSink> { ++reopened; return std::make_unique<FakeInput>(reopenedLog); });
        }, 0);
        auto frames = [&rig] {
            rig.pump();
            return int(std::count_if(rig.records.cbegin(), rig.records.cend(), [](const auto &r) { return Wire::videoFrame(r).has_value(); }));
        };
        QTRY_VERIFY(controlled->starts >= 1);
        controlled->deliver();
        QTRY_VERIFY(frames() >= 1);
        const int before = frames();
        badReads = 1; // one bad read, then good again
        QTRY_COMPARE(rig.input.closes, 1); // the first bad read closed the input
        controlled->deliver();
        controlled->deliver();
        QTest::qWait(100);
        QCOMPARE(frames(), before); // zero pictures after the first bad read
        QTRY_COMPARE(reopened, 1);
        controlled->deliver();
        QTRY_VERIFY(frames() > before); // pictures flow again
    }

    void noPictureLeavesWhenTheLoginWindowIsGone()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        bool onConsole = true;
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&onConsole] { return onConsole; }, 20);
            worker.setLoginWindowGate(goTwiceThen(LoginWindowGate::UserOwnsConsole));
        }, 0);
        auto frames = [&rig] {
            rig.pump();
            return int(std::count_if(rig.records.cbegin(), rig.records.cend(), [](const auto &r) { return Wire::videoFrame(r).has_value(); }));
        };
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(controlled->starts >= 1);
        controlled->deliver();
        QTRY_VERIFY(frames() >= 1);
        const int before = frames();
        onConsole = false;
        QTRY_COMPARE(rig.input.closes, 1);
        controlled->deliver(); // between the first and the second bad read
        QTRY_COMPARE(finished.size(), 1); // the second bad read ends the worker
        QCOMPARE(finished.first().first().toInt(), 0);
        controlled->deliver();
        QTest::qWait(50);
        QCOMPARE(frames(), before);
    }

    // ---- final fix wave, B7: the LoginWindow plist restarts only after a non-zero exit ----

    void twoUnreadableConsoleReadsStopInputAndFramesAndExitOne()
    {
        auto source = std::make_unique<ControlledSource>();
        auto *controlled = source.get();
        bool onConsole = true;
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&onConsole] { return onConsole; }, 20);
            worker.setLoginWindowGate(goTwiceThen(LoginWindowGate::Wait)); // no user is confirmed: unreadable, or the signals disagree
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QTRY_VERIFY(controlled->starts >= 1);
        onConsole = false;
        QTRY_COMPARE(finished->size(), 1);
        QCOMPARE(finished->first().first().toInt(), 1); // launchd starts a worker again; exit 0 would leave the login window without one
        QCOMPARE(rig.worker->finishReason(), FinishReason::ConsoleUnreadable);
        QCOMPARE(rig.input.closes, 1);
    }

    void aLoginWindowWorkerWithoutAGateNeverExitsZeroOnTheWatch()
    {
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([] { return false; }, 20);
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QTRY_COMPARE(finished->size(), 1);
        QCOMPARE(finished->first().first().toInt(), 1);
    }

    void aBrokerStopAtTheLoginWindowExitsOneButAUserWorkerStillExitsZero()
    {
        {
            Rig rig({}, {}, {}, [](MacWorker &worker) { worker.setLoginWindow(true); }, 0);
            QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
            QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
            rig.broker.write(Wire::frame(Wire::Kind::Stop));
            QTRY_COMPARE(finished.size(), 1);
            QCOMPARE(finished.first().first().toInt(), 1);
            QCOMPARE(rig.worker->finishReason(), FinishReason::BrokerStopped);
        }
        Rig user; // the user worker's plist restarts it always: unchanged
        QSignalSpy finished(user.worker.get(), &MacWorker::finished);
        user.broker.write(Wire::frame(Wire::Kind::Stop));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void aLostBrokerAtTheLoginWindowExitsOne()
    {
        Rig rig({}, {}, {}, [](MacWorker &worker) { worker.setLoginWindow(true); }, 0);
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.abort();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void aGateThatCannotConfirmTheLoginWindowWaitsInTheProcessInsteadOfEnding()
    {
        for (const bool atCapture : {false, true}) {
            auto source = std::make_unique<ControlledSource>();
            ControlledSource *controlled = source.get();
            std::unique_ptr<QSignalSpy> finished;
            Rig rig({}, std::move(source), {}, [&](MacWorker &worker) {
                worker.setLoginWindow(true);
                worker.setLoginWindowGate([atCapture](bool capture) { return capture == atCapture ? LoginWindowGate::Wait : LoginWindowGate::Go; });
                finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
            }, 0);
            QCOMPARE(controlled->starts, 0); // never captured
            QCOMPARE(finished->size(), 1);
            QCOMPARE(rig.worker->finishReason(), FinishReason::ConsoleUnconfirmed);
            QVERIFY(retryAfterFinish(rig.worker->finishReason())); // the process asks again; this is not an exit that launchd would not undo
        }
    }

    // ---- B8: the watch runs at the interval it is given (the product gives 100 ms) ----

    void theConsoleWatchRunsAtTheConfiguredInterval()
    {
        int reads = 0;
        Rig rig({}, {}, {}, [&reads](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&reads] { ++reads; return true; }, LoginWindowWatchMs);
        }, 0);
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        reads = 0;
        QTest::qWait(560);
        QVERIFY2(reads >= 4 && reads <= 6, qPrintable(QString::number(reads))); // about one per 100 ms; a 500 ms timer would give one
    }

    void theLoginWindowWorkerEndsItsInputWhenTheBrokerStopsIt()
    {
        {
            Rig rig({}, {}, {}, [](MacWorker &worker) { worker.setLoginWindow(true); worker.setLoginWindowConsoleWatch([] { return true; }, 20); }, 0);
            QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
            QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
            rig.broker.write(Wire::frame(Wire::Kind::Stop));
            QTRY_COMPARE(finished.size(), 1);
            QCOMPARE(rig.input.closes, 1);
        }
        Rig lost({}, {}, {}, [](MacWorker &worker) { worker.setLoginWindow(true); }, 0); // the broker vanishes
        QSignalSpy finished(lost.worker.get(), &MacWorker::finished);
        lost.broker.abort();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(lost.input.closes, 1);
    }

    // Input closed by the watch, then the broker stops: still exactly one close, no crash.
    void watchClosedThenStopClosesOnce()
    {
        QList<bool> reads{false, true, true, true};
        InputLog reopenedLog;
        int opened = 0;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowConsoleWatch([&reads] { return reads.size() > 1 ? reads.takeFirst() : reads.first(); }, 30);
            worker.setInputFactory([&]() -> std::unique_ptr<InputSink> { ++opened; return std::make_unique<FakeInput>(reopenedLog); });
        }, 0);
        QTRY_COMPARE(rig.input.closes, 1);
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::Stop)); // before or after the reopen: either way one close per input
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(rig.input.closes, 1); // the first input was closed by the watch only
        QCOMPARE(reopenedLog.closes, opened); // a reopened input is closed once by the end, never twice
    }

    void aUserWorkerNeverAsksAboutTheLoginWindow()
    {
        int asked = 0;
        Rig rig({}, {}, {}, [&asked](MacWorker &worker) { worker.setLoginWindowConsoleWatch([&asked] { ++asked; return false; }, 20); });
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        QTest::qWait(150);
        QCOMPARE(asked, 0);
        QCOMPARE(rig.input.closes, 0);
    }

    // A failure that ends an attempt never leaves the input path open: the end of every worker closes it.
    void everyEndClosesTheInputPath()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.worker->requestStop();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(rig.input.closes, 1);
    }

    // ---- the gate: a login-window worker never greets or captures a user's desktop ----
    void aUserOnTheConsoleBeforeTheGreetingMeansNoGreetingAndACleanExit()
    {
        std::unique_ptr<QSignalSpy> finished;
        int asks = 0;
        Rig rig({}, {}, {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowGate([&asks](bool) { ++asks; return LoginWindowGate::UserOwnsConsole; });
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QCOMPARE(finished->size(), 1);
        QCOMPARE(finished->first().first().toInt(), LoginWindowExit::UserOwnsConsole);
        QCOMPARE(asks, 1);
        rig.pump();
        QVERIFY(rig.records.isEmpty()); // no Hello, nothing at all
    }

    void aUserWhoTakesTheConsoleBeforeCaptureStopsTheCapture()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        std::unique_ptr<QSignalSpy> finished;
        QList<bool> atCapture;
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowGate([&atCapture](bool capture) {
                atCapture.append(capture);
                return capture ? LoginWindowGate::UserOwnsConsole : LoginWindowGate::Go; // the console changes between the two reads
            });
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QCOMPARE(atCapture, (QList<bool>{false, true}));
        QCOMPARE(controlled->starts, 0); // capture never started
        QCOMPARE(finished->size(), 1);
        QCOMPARE(finished->first().first().toInt(), LoginWindowExit::UserOwnsConsole);
    }

    void noDisplaysAtCaptureIsAWaitNotAnExit()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowGate([](bool capture) { return capture ? LoginWindowGate::NoDisplays : LoginWindowGate::Go; });
            finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
        }, 0);
        QCOMPARE(controlled->starts, 0);
        QCOMPARE(finished->size(), 1);
        QCOMPARE(finished->first().first().toInt(), 0);
        QVERIFY(retryAfterFinish(rig.worker->finishReason())); // the process polls again; launchd never sees a non-zero exit
    }

    void aLoginWindowOnTheConsoleGreetsAndCaptures()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source), {}, [](MacWorker &worker) {
            worker.setLoginWindow(true);
            worker.setLoginWindowGate([](bool) { return LoginWindowGate::Go; });
        }, 0);
        QTRY_VERIFY(rig.saw(Wire::Kind::Hello));
        QCOMPARE(controlled->starts, 1);
    }

    // Review Focus 5: nothing the hand-over logs names a key, a character or a position.
    void theHandOverLogNamesNoInput()
    {
        static QStringList lines;
        lines.clear();
        struct HandlerGuard {
            QtMessageHandler previous = qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &message) { lines.append(message); });
            ~HandlerGuard() { qInstallMessageHandler(previous); }
        } guard;
        QList<bool> reads{true, false, false};
        std::unique_ptr<QSignalSpy> finished;
        {
            Rig rig({}, {}, {}, [&](MacWorker &worker) {
                worker.setLoginWindow(true);
                worker.setLoginWindowConsoleWatch([&reads] { return reads.size() > 1 ? reads.takeFirst() : reads.first(); }, 20);
                finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished);
            }, 0);
            QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
            Wire::Input key;
            key.type = Wire::Input::Type::Key;
            key.eventType = QEvent::KeyPress;
            key.nativeScanCode = 31415;
            key.position = QPointF(27182, 16180);
            rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
            rig.broker.write(Wire::frame(key));
            QTRY_COMPARE(finished->size(), 1);
        }
        const QString all = lines.join(u'\n');
        QVERIFY2(all.contains(QStringLiteral("login window is no longer on the console")), qPrintable(all));
        for (const QString &forbidden : {QStringLiteral("31415"), QStringLiteral("27182"), QStringLiteral("16180"), QStringLiteral("scan"), QStringLiteral("keycode"),
                                         QStringLiteral("Key"), QStringLiteral("text="), QStringLiteral("position")}) {
            QVERIFY2(!all.contains(forbidden), qPrintable(forbidden + QStringLiteral(" in: ") + all));
        }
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

    // A refused or lost picture asks for a keyframe each time; fewer than the limit in a row change nothing else.
    void failuresBelowTheLimitRecoverAndResetTheCount()
    {
        auto encoder = std::make_unique<FakeEncoder>();
        FakeEncoder *fake = encoder.get();
        fake->failEncodes = MacWorker::MaxLostPictures - 1;
        Rig rig(std::move(encoder));
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(fake->opens, 1);
        QCOMPARE(fake->keyFrames, MacWorker::MaxLostPictures - 1);
        // A good picture came between: another run just below the limit still does not reopen.
        fake->failEncodes = MacWorker::MaxLostPictures - 1;
        QTRY_COMPARE(fake->keyFrames, 2 * (MacWorker::MaxLostPictures - 1));
        QTest::qWait(100);
        QCOMPARE(fake->opens, 1);
        QVERIFY(rig.lastFrame());
    }

    void theLimitInARowReopensTheEncoderOnce()
    {
        auto encoder = std::make_unique<FakeEncoder>();
        FakeEncoder *fake = encoder.get();
        fake->failEncodes = MacWorker::MaxLostPictures;
        Rig rig(std::move(encoder));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_COMPARE(fake->opens, 2);
        QTRY_VERIFY(rig.lastFrame()); // pictures flow again
        QTest::qWait(100);
        QCOMPARE(fake->opens, 2);
        QCOMPARE(finished.size(), 0);
    }

    void aReopenThatFailsEndsTheWorkerAndClosesTheConnection()
    {
        auto encoder = std::make_unique<FakeEncoder>();
        FakeEncoder *fake = encoder.get();
        fake->failEncodes = MacWorker::MaxLostPictures;
        fake->reopenFails = true;
        Rig rig(std::move(encoder));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
        QTRY_COMPARE(rig.broker.state(), QLocalSocket::UnconnectedState);
    }

    void aFailureThatSurvivesTheReopenEndsTheWorker()
    {
        auto encoder = std::make_unique<FakeEncoder>();
        FakeEncoder *fake = encoder.get();
        fake->alwaysFail = true;
        Rig rig(std::move(encoder));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
        QCOMPARE(fake->opens, 2); // opened, reopened once, then given up
        QCOMPARE(fake->encodes, 2 * MacWorker::MaxLostPictures);
        QTRY_COMPARE(rig.broker.state(), QLocalSocket::UnconnectedState);
    }

    void aLostPictureAsksForOneKeyframeAndCountsTowardTheSameLimit()
    {
        {
            auto encoder = std::make_unique<FakeEncoder>();
            FakeEncoder *fake = encoder.get();
            fake->lostPictures = 2;
            Rig rig(std::move(encoder));
            QTRY_VERIFY(rig.lastFrame());
            QTRY_COMPARE(fake->keyFrames, 2); // once per loss
            QCOMPARE(fake->opens, 1);
        }
        auto encoder = std::make_unique<FakeEncoder>();
        FakeEncoder *fake = encoder.get();
        fake->alwaysLose = true;
        Rig rig(std::move(encoder));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
        QCOMPARE(fake->opens, 2);
    }

    void aMissingPermissionIsReportedAndEndsTheWorkerWithoutCapturing()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        auto permissions = std::make_shared<FakePermissions>();
        permissions->state = {false, true};
        // start() reports the missing permission and finishes before the Rig's constructor returns: the spy has to exist before that.
        std::unique_ptr<QSignalSpy> finished;
        Rig rig({}, std::move(source), permissions, [&finished](MacWorker &worker) { finished = std::make_unique<QSignalSpy>(&worker, &MacWorker::finished); });
        QVERIFY(finished);
        QTRY_VERIFY(rig.errorPayload());
        QCOMPARE(*rig.errorPayload(), QByteArray("permission-missing: screen-recording"));
        QCOMPARE(finished->size(), 1); // a spy created after the Rig would have seen nothing: this fails if the worker does not finish
        QCOMPARE(finished->first().first().toInt(), 1);
        QCOMPARE(controlled->starts, 0);
    }

    void allowedPermissionsStartTheCapture()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source), std::make_shared<FakePermissions>());
        QCOMPARE(controlled->starts, 1);
        QVERIFY(!rig.errorPayload());
    }

    void aSourceThatLosesItsPermissionTellsTheBroker()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        controlled->failed({FrameSource::Failure::Kind::PermissionDenied, QStringLiteral("declined")});
        QTRY_VERIFY(rig.errorPayload());
        QCOMPARE(*rig.errorPayload(), QByteArray("permission-missing: screen-recording"));
        QTRY_COMPARE(finished.size(), 1);
    }

    void aFatalSourceEndsTheWorkerAndATransientOneDoesNot()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        controlled->failed({FrameSource::Failure::Kind::Transient, QStringLiteral("retrying")});
        QTest::qWait(100);
        QCOMPARE(finished.size(), 0);
        controlled->failed({FrameSource::Failure::Kind::Fatal, QStringLiteral("gave up")});
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 1);
        QVERIFY(!rig.errorPayload()); // not a permission problem: the broker is told nothing special
    }

    void withoutACursorReaderThePointerStaysInThePicture()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        controlled->deliver();
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        QVERIFY(controlled->showsCursor.isEmpty()); // the source keeps its default: the pointer is drawn into the picture
        const auto shapes = cursorShapes(rig);
        QCOMPARE(shapes.size(), 1);
        QCOMPARE(shapes.first().type, Wire::CursorShape::Type::Hidden);
    }

    void anUnreadableCursorKeepsThePointerInThePicture()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        auto reader = std::make_unique<FakeCursorReader>();
        reader->works = false;
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) { worker.setCursorReader(std::move(reader)); });
        controlled->deliver();
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        QTest::qWait(150);
        QVERIFY(controlled->showsCursor.isEmpty()); // exactly today's behaviour
        const auto shapes = cursorShapes(rig);
        QCOMPARE(shapes.size(), 1);
        QCOMPARE(shapes.first().type, Wire::CursorShape::Type::Hidden);
    }

    void aReadableCursorIsSentAndLeftOutOfThePicture()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        auto reader = std::make_unique<FakeCursorReader>();
        FakeCursorReader *fake = reader.get();
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) { worker.setCursorReader(std::move(reader)); });
        QCOMPARE(controlled->showsCursor, QList<bool>{false});
        QCOMPARE(controlled->startsWhenSet, QList<int>{0}); // decided before the capture opens
        controlled->deliver();
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        auto shapes = cursorShapes(rig);
        QCOMPARE(shapes.size(), 1);
        QCOMPARE(shapes.first().type, Wire::CursorShape::Type::Image);
        QCOMPARE(shapes.first().size, QSize(4, 4));
        fake->counter = 2; // the same image set again: nothing new goes out
        QTest::qWait(200);
        QCOMPARE(cursorShapes(rig).size(), 1);
        QCOMPARE(controlled->showsCursor, QList<bool>{false});
    }

    void aCursorThatCannotBeReadForTwoSecondsGoesBackIntoThePictureOnce()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        auto reader = std::make_unique<FakeCursorReader>();
        FakeCursorReader *fake = reader.get();
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) { worker.setCursorReader(std::move(reader)); });
        controlled->deliver();
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        fake->works = false;
        fake->counter = 2;
        QTRY_COMPARE_WITH_TIMEOUT(controlled->showsCursor, (QList<bool>{false, true}), 4000);
        QVERIFY(controlled->resends >= 1);
        QTRY_COMPARE(cursorShapes(rig).last().type, Wire::CursorShape::Type::Hidden);
        const int sent = cursorShapes(rig).size();
        fake->works = true; // no flapping: it stays in the picture
        fake->counter = 3;
        QTest::qWait(300);
        QCOMPARE(controlled->showsCursor, (QList<bool>{false, true}));
        QCOMPARE(cursorShapes(rig).size(), sent);
    }

    void aPointerMoveShowsTheCursorAgainWhileMacOsKeepsItHidden()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        auto reader = std::make_unique<FakeCursorReader>();
        FakeCursorReader *fake = reader.get();
        Rig rig({}, std::move(source), {}, [&](MacWorker &worker) { worker.setCursorReader(std::move(reader)); });
        controlled->deliver();
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        QTest::qWait(100); // visible is seen
        fake->shown = false; // the user typed
        QTRY_COMPARE(cursorShapes(rig).last().type, Wire::CursorShape::Type::Hidden);
        const int before = cursorShapes(rig).size();
        Wire::Input press; // a button press and a wheel turn are not moves
        press.type = Wire::Input::Type::Mouse;
        press.eventType = QEvent::MouseButtonPress;
        press.position = QPointF(200, 100);
        rig.broker.write(Wire::frame(press));
        Wire::Input wheel = press;
        wheel.type = Wire::Input::Type::Wheel;
        wheel.eventType = QEvent::Wheel;
        rig.broker.write(Wire::frame(wheel));
        QTest::qWait(200);
        QCOMPARE(cursorShapes(rig).size(), before);
        Wire::Input move = press;
        move.eventType = QEvent::MouseMove;
        rig.broker.write(Wire::frame(move));
        QTRY_COMPARE(cursorShapes(rig).last().type, Wire::CursorShape::Type::Image);
    }

    void theClientIsToldToShowNoPointerOfItsOwn()
    {
        Rig rig;
        QTRY_VERIFY(rig.saw(Wire::Kind::Ready));
        QTRY_VERIFY(rig.saw(Wire::Kind::Cursor));
        for (const auto &record : rig.records) {
            if (const auto cursor = Wire::cursorShape(record)) {
                QCOMPARE(cursor->type, Wire::CursorShape::Type::Hidden);
                return;
            }
        }
        QFAIL("no cursor record");
    }

    void aKeyframeRequestAsksTheSourceForAPictureAgain()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        controlled->deliver();
        QTRY_VERIFY(rig.lastFrame());
        QCOMPARE(controlled->resends, 0);
        rig.broker.write(Wire::frame(Wire::Kind::RequestKeyFrame));
        QTRY_COMPARE(controlled->resends, 1);
    }

    void aNewCodecAsksTheSourceForAPictureToStartFrom()
    {
        auto source = std::make_unique<ControlledSource>();
        ControlledSource *controlled = source.get();
        Rig rig({}, std::move(source));
        controlled->deliver();
        QTRY_VERIFY(rig.lastFrame());
        Wire::EncoderConfig config;
        config.generation = 3;
        config.codec = VideoCodec::Hevc;
        rig.broker.write(Wire::frame(Wire::ControlState{3, true}));
        rig.broker.write(Wire::frame(config));
        QTRY_COMPARE(controlled->resends, 1);
    }

    void pointerInputIsClampedToTheScreenAndNonsenseIsDropped()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        const auto send = [&rig](QPointF position) {
            Wire::Input input;
            input.type = Wire::Input::Type::Mouse;
            input.eventType = QEvent::MouseMove;
            input.position = position;
            rig.broker.write(Wire::frame(input));
        };
        send(QPointF(100000, 100000));
        send(QPointF(-50, -50));
        send(QPointF(std::nan(""), 10));
        send(QPointF(1e300, std::numeric_limits<double>::infinity()));
        send(QPointF(320, 240)); // the sentinel: it arrives after the others, so they have all been seen
        QTRY_COMPARE(rig.input.positions.size(), 3);
        QCOMPARE(rig.input.positions.at(0), QPointF(419.5, 289.5)); // the last pixel of a 640x480 picture on a 320x240 screen at (100, 50)
        QCOMPARE(rig.input.positions.at(1), QPointF(100, 50));
        QCOMPARE(rig.input.positions.at(2), QPointF(260, 170));
    }

    void keysNeedNoScreenAndRelativeMovesAreScaled()
    {
        FrameSource::Geometry geometry{QSize(640, 480), QRect(100, 50, 320, 240), QStringLiteral("g")};
        QCOMPARE(*MacWorker::deltaFor(geometry, QPointF(10, 6)), QPointF(5, 3));
        QVERIFY(!MacWorker::deltaFor(geometry, QPointF(std::nan(""), 1)));
        QVERIFY(!MacWorker::pointFor({}, QPointF(1, 1))); // no screen yet
        // Empty geometry: the delta passes through unscaled on purpose (a relative move needs no screen).
        QCOMPARE(*MacWorker::deltaFor({}, QPointF(10, 6)), QPointF(10, 6));
        Rig rig({}, std::make_unique<ControlledSource>()); // no picture, so no geometry
        rig.broker.write(Wire::frame(Wire::ControlState{1, true}));
        Wire::Input key;
        key.type = Wire::Input::Type::Key;
        key.eventType = QEvent::KeyPress;
        key.nativeScanCode = 30;
        rig.broker.write(Wire::frame(key));
        QTRY_COMPARE(rig.input.positions.size(), 1);
        QCOMPARE(rig.input.positions.first(), QPointF());
    }

    void requestStopReleasesEverythingHeldAndEndsWithZero()
    {
        Rig rig;
        QTRY_VERIFY(rig.lastFrame());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        const int before = rig.input.releases;
        rig.worker->requestStop();
        QCOMPARE(rig.input.releases, before + 1);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void theEncoderCannotBeReplacedOnceTheWorkerHasStarted()
    {
        Rig rig;
        QVERIFY(!rig.worker->setEncoder(std::make_unique<VtEncoder>()));
        QVERIFY(!rig.worker->setEncoder({}));
    }
};

QTEST_GUILESS_MAIN(MacWorkerTest)
#include "MacWorkerTest.moc"
