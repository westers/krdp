// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <climits>
#include <memory>

#include "ConsoleWorkerWire.h"
#include "InputEnvironment.h"
#include "LocalPair.h"
#include "MacWorker.h"
#include "Permissions.h"
#include "PlannedInputSink.h"
#include "TestPatternSource.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;

namespace
{
using EventLog = std::shared_ptr<QList<PlannedEvent>>;

class RecordingPoster final : public EventPoster
{
public:
    explicit RecordingPoster(EventLog log)
        : m_log(std::move(log))
    {
    }
    void post(const PlannedEvent &event) override { m_log->append(event); }

private:
    EventLog m_log;
};

class FakeEnvironment final : public InputEnvironment
{
public:
    InputContext current;
    InputContext context() const override { return current; }
    bool secureInputEnabled() const override { return false; }
};

class FakePermissions final : public Permissions
{
public:
    PermissionState state{true, true};
    PermissionState check() const override { return state; }
    void request(PermissionKind) override {}
};

QStringList g_messages;
QtMessageHandler g_previousHandler = nullptr;
void captureMessage(QtMsgType, const QMessageLogContext &, const QString &message)
{
    g_messages.append(message);
}
struct LogCapture {
    LogCapture()
    {
        g_messages.clear();
        g_previousHandler = qInstallMessageHandler(captureMessage);
    }
    ~LogCapture() { qInstallMessageHandler(g_previousHandler); }
};

/** A worker over a real socket pair with the real sink and a recording poster; the screen is the test pattern (1:1 pixels and points). */
struct Rig {
    QTemporaryDir directory;
    QLocalSocket broker;
    Wire::Deframer deframer;
    bool pictureSeen = false;
    EventLog events = std::make_shared<QList<PlannedEvent>>();
    std::shared_ptr<FakeEnvironment> environment = std::make_shared<FakeEnvironment>();
    std::shared_ptr<FakePermissions> permissions = std::make_shared<FakePermissions>();
    std::unique_ptr<MacWorker> worker;

    Rig()
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<TestPatternSource>(QSize(640, 480)),
                                             std::make_unique<PlannedInputSink>(std::make_unique<RecordingPoster>(events), environment),
                                             Wire::EncoderCaps{});
        worker->setPermissions(permissions);
        worker->setPermissionRecheckInterval(100); // every positive wait below is at least 30 times this
        worker->start(pair.client, 501);
    }
    /** The worker maps pointer input only once it knows the screen: wait for its first picture. */
    bool gotPicture()
    {
        deframer.feed(broker.readAll());
        while (const auto record = deframer.next()) {
            if (Wire::videoFrame(*record)) pictureSeen = true;
        }
        return pictureSeen;
    }
    void control(quint64 generation, bool active) { broker.write(Wire::frame(Wire::ControlState{generation, active})); }
    void send(const Wire::Input &input) { broker.write(Wire::frame(input)); }
    void key(quint32 evdev, bool down)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
        input.nativeScanCode = evdev;
        send(input);
    }
    void mouse(QEvent::Type type, double x, double y, Qt::MouseButton button = Qt::NoButton)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Mouse;
        input.eventType = type;
        input.position = QPointF(x, y);
        input.button = button;
        send(input);
    }
};
}

class MacWorkerInputTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void wireRecordsBecomePlannedEventsAndNeedControl()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.key(125, true); // nobody has control yet: ignored
        rig.control(1, true);
        rig.key(125, true); // Windows key
        rig.key(46, true); // C
        rig.key(46, false);
        rig.key(125, false);
        rig.mouse(QEvent::MouseMove, 200, 100);
        QTRY_COMPARE(rig.events->size(), 5);
        const QList<PlannedEvent> &events = *rig.events;
        QCOMPARE(events[0].keyCode, quint16(Key::Command));
        QCOMPARE(events[1].keyCode, quint16(Key::ANSI_C));
        QCOMPARE(events[1].flags, Flag::Command);
        QCOMPARE(events[3].flags, quint64(0));
        QVERIFY(events[4].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(events[4].point, QPointF(200, 100));
    }

    void aClickReachesTheMacAtTheMappedPlaceAfterItsMove()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.control(1, true);
        rig.mouse(QEvent::MouseButtonPress, 300, 200, Qt::LeftButton);
        rig.mouse(QEvent::MouseButtonRelease, 300, 200, Qt::LeftButton);
        QTRY_COMPARE(rig.events->size(), 3);
        QVERIFY((*rig.events)[0].kind == PlannedEvent::Kind::MouseMove);
        QVERIFY((*rig.events)[1].kind == PlannedEvent::Kind::MouseButton && (*rig.events)[1].down);
        QCOMPARE((*rig.events)[1].point, QPointF(300, 200));
        QVERIFY((*rig.events)[2].kind == PlannedEvent::Kind::MouseButton && !(*rig.events)[2].down);
    }

    // Disconnect, the broker's Stop, SIGTERM, losing control and losing Accessibility all end with the button and the key released, in that order.
    void disconnectStopSigtermAndControlLossReleaseWhatIsHeld()
    {
        enum class End { Disconnect, Stop, Sigterm, ControlLoss, PermissionLoss };
        for (const End end : {End::Disconnect, End::Stop, End::Sigterm, End::ControlLoss, End::PermissionLoss}) {
            Rig rig;
            QTRY_VERIFY(rig.gotPicture());
            rig.control(1, true);
            rig.key(29, true); // Control
            rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
            QTRY_COMPARE(rig.events->size(), 3); // key, move, button
            switch (end) {
            case End::Disconnect:
                rig.broker.abort();
                break;
            case End::Stop:
                rig.broker.write(Wire::frame(Wire::Kind::Stop));
                break;
            case End::Sigterm:
                rig.worker->requestStop(); // what workermain does on SIGTERM
                break;
            case End::ControlLoss:
                rig.control(2, false);
                break;
            case End::PermissionLoss:
                rig.permissions->state.accessibility = false; // the recheck timer ends the session
                break;
            }
            QTRY_COMPARE_WITH_TIMEOUT(rig.events->size(), 5, 5000);
            const QList<PlannedEvent> &events = *rig.events;
            QVERIFY2(events[3].kind == PlannedEvent::Kind::MouseButton && !events[3].down, qPrintable(QString::number(int(end))));
            QCOMPARE(events[3].flags, Flag::Control);
            QCOMPARE(events[4].keyCode, quint16(Key::Control));
            QVERIFY(!events[4].down);
            QCOMPARE(events[4].flags, quint64(0));
            QTest::qWait(50);
            QCOMPARE(rig.events->size(), 5); // nothing is released twice
        }
    }

    // Control passing from one active generation straight to another is a hand-over: what the first held is let go.
    void controlPassingToAnotherGenerationReleasesWhatIsHeld()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.control(1, true);
        rig.key(29, true);
        rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
        QTRY_COMPARE(rig.events->size(), 3);
        rig.control(2, true);
        QTRY_COMPARE_WITH_TIMEOUT(rig.events->size(), 5, 5000);
        QVERIFY((*rig.events)[3].kind == PlannedEvent::Kind::MouseButton && !(*rig.events)[3].down);
        QCOMPARE((*rig.events)[4].keyCode, quint16(Key::Control));
        QVERIFY(!(*rig.events)[4].down);
        rig.control(2, true); // the same state again is no hand-over
        QTest::qWait(150);
        QCOMPARE(rig.events->size(), 5);
        rig.key(30, true); // the new owner can type
        QTRY_COMPARE(rig.events->size(), 6);
    }

    // Input that arrives when nobody (or nobody any more) has control is not injected; input records carry no generation of their own.
    void inputWithoutControlIsNotInjected()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.key(30, true);
        rig.mouse(QEvent::MouseMove, 5, 5);
        rig.control(1, true);
        rig.control(2, false); // control is gone
        rig.key(30, true);
        rig.mouse(QEvent::MouseButtonPress, 5, 5, Qt::LeftButton);
        rig.control(3, true); // a later owner: only what follows this record counts
        rig.mouse(QEvent::MouseMove, 7, 7);
        QTRY_COMPARE(rig.events->size(), 1);
        QVERIFY((*rig.events)[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE((*rig.events)[0].point, QPointF(7, 7));
        QTest::qWait(150);
        QCOMPARE(rig.events->size(), 1);
    }

    // Ordinary typing, pointing and scrolling log nothing that carries what was typed or where: only the fixed phrases of the sink.
    void ordinaryInputLogsOnlyFixedPhrases()
    {
        LogCapture capture;
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.control(1, true);
        rig.key(30, true); // A
        rig.key(30, false);
        rig.mouse(QEvent::MouseMove, 123, 321);
        Wire::Input wheel;
        wheel.type = Wire::Input::Type::Wheel;
        wheel.eventType = QEvent::Wheel;
        wheel.position = QPointF(222, 111);
        wheel.angleDelta = QPoint(0, 120);
        rig.send(wheel);
        QTRY_COMPARE(rig.events->size(), 4);
        QTest::qWait(150);
        const QRegularExpression fixed(QStringLiteral("^(Key input refused|Text input refused|Key input dropped|Input dropped): [A-Za-z. ]+; "
                                                      "secure input (on|off); [0-9]+ event\\(s\\) since the last line$|^Keyboard input while the Mac is locked; secure input (on|off)$"));
        for (const QString &message : std::as_const(g_messages)) {
            QVERIFY2(fixed.match(message).hasMatch(), qPrintable(message));
        }
    }

    void garbageDoesNotEndTheWorkerOrReachTheMac()
    {
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.control(1, true);
        Wire::Input relative;
        relative.type = Wire::Input::Type::RelativePointer;
        relative.eventType = QEvent::MouseMove;
        relative.position = QPointF(5, 5);
        rig.send(relative);
        rig.key(0xFFFFFFFFu, true);
        rig.key(0, true); // neither a scancode nor a keysym
        Wire::Input wheel;
        wheel.type = Wire::Input::Type::Wheel;
        wheel.eventType = QEvent::Wheel;
        wheel.position = QPointF(1e30, -1e30); // far outside the picture: clamped by the worker
        wheel.angleDelta = QPoint(INT_MAX, INT_MIN);
        rig.send(wheel);
        QTRY_COMPARE(rig.events->size(), 1); // only the wheel got through, clamped
        QVERIFY((*rig.events)[0].kind == PlannedEvent::Kind::Scroll);
        QCOMPARE((*rig.events)[0].scrollX, -800); // wire INT_MAX right, clamped to 20 notches, negated for the Mac
        QCOMPARE((*rig.events)[0].scrollY, 800); // wire INT_MIN up
        QTest::qWait(150);
        QCOMPARE(finished.size(), 0);
    }

    void nothingTypedAppearsInAnyLogLine()
    {
        LogCapture capture;
        Rig rig;
        QTRY_VERIFY(rig.gotPicture());
        rig.environment->current = InputContext{true, false}; // locked, not U.S.: every key is refused and logged
        rig.control(1, true);
        rig.key(30, true);
        Wire::Input text;
        text.type = Wire::Input::Type::Key;
        text.eventType = QEvent::KeyPress;
        text.nativeVirtualKey = 0xDF; // sharp s
        rig.send(text);
        QTRY_VERIFY(std::any_of(g_messages.cbegin(), g_messages.cend(), [](const QString &message) { return message.startsWith(QStringLiteral("Key input refused")); }));
        QVERIFY(rig.events->isEmpty());
        const QRegularExpression refusal(QStringLiteral("^(Key input refused|Text input refused|Key input dropped|Input dropped): [A-Za-z. ]+; "
                                                        "secure input (on|off); [0-9]+ event\\(s\\) since the last line$"));
        for (const QString &message : std::as_const(g_messages)) {
            QVERIFY(!message.contains(QChar(0xDF)));
            const bool fromTheSink = message.startsWith(QStringLiteral("Key input")) || message.startsWith(QStringLiteral("Text input"))
                || message.startsWith(QStringLiteral("Input dropped"));
            if (fromTheSink) QVERIFY2(refusal.match(message).hasMatch(), qPrintable(message));
        }
    }
};

QTEST_GUILESS_MAIN(MacWorkerInputTest)
#include "MacWorkerInputTest.moc"
