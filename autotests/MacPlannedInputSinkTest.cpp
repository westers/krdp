// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QRegularExpression>
#include <QTest>

#include <memory>

#include "PlannedInputSink.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;

namespace
{
class RecordingPoster final : public EventPoster
{
public:
    explicit RecordingPoster(QList<PlannedEvent> &log)
        : m_log(log)
    {
    }
    void post(const PlannedEvent &event) override { m_log.append(event); }

private:
    QList<PlannedEvent> &m_log;
};

/** Says when it is destroyed: the real login-window poster stops its helper in its destructor. */
class MortalPoster final : public EventPoster
{
public:
    MortalPoster(QList<PlannedEvent> &log, bool &destroyed)
        : m_log(log)
        , m_destroyed(destroyed)
    {
    }
    ~MortalPoster() override { m_destroyed = true; }
    void post(const PlannedEvent &event) override { m_log.append(event); }

private:
    QList<PlannedEvent> &m_log;
    bool &m_destroyed;
};

class FakeEnvironment final : public InputEnvironment
{
public:
    InputContext current;
    bool secure = false;
    mutable int reads = 0;
    InputContext context() const override
    {
        ++reads;
        return current;
    }
    bool secureInputEnabled() const override { return secure; }
};

// Every message Qt would log while a test runs.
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

/** The sink under test with a fake clock; `log` is declared first so it outlives the sink, which releases into it on destruction. */
struct Rig {
    QList<PlannedEvent> log;
    std::shared_ptr<FakeEnvironment> environment = std::make_shared<FakeEnvironment>();
    qint64 now = 0;
    std::unique_ptr<PlannedInputSink> sink;

    Rig()
        : sink(std::make_unique<PlannedInputSink>(std::make_unique<RecordingPoster>(log), environment, InputPlannerOptions{}, [this] { return now; }))
    {
    }
    void key(quint32 evdev, bool down)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
        input.nativeScanCode = evdev;
        sink->inject(input, QPointF());
    }
    void text(quint32 keysym)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = QEvent::KeyPress;
        input.nativeVirtualKey = keysym;
        sink->inject(input, QPointF());
    }
    void mouse(QEvent::Type type, double x, double y, Qt::MouseButton button = Qt::NoButton)
    {
        Wire::Input input;
        input.type = Wire::Input::Type::Mouse;
        input.eventType = type;
        input.button = button;
        sink->inject(input, QPointF(x, y));
    }
    void move(double x, double y) { mouse(QEvent::MouseMove, x, y); }
};
}

class MacPlannedInputSinkTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // Review Focus 3: close() ends the poster (and with it a login-window input helper); nothing is posted afterwards, nothing crashes.
    void closeDestroysThePosterAndLaterInputIsDropped()
    {
        QList<PlannedEvent> log;
        bool destroyed = false;
        auto environment = std::make_shared<FakeEnvironment>();
        PlannedInputSink sink(std::make_unique<MortalPoster>(log, destroyed), environment);
        Wire::Input input;
        input.type = Wire::Input::Type::Key;
        input.eventType = QEvent::KeyPress;
        input.nativeScanCode = 46;
        sink.inject(input, QPointF());
        const qsizetype posted = log.size();
        QVERIFY(posted > 0);
        QVERIFY(!destroyed);
        sink.close();
        QVERIFY(destroyed);
        sink.close(); // twice is safe
        input.eventType = QEvent::KeyRelease;
        sink.inject(input, QPointF());
        Wire::Input move;
        move.type = Wire::Input::Type::Mouse;
        move.eventType = QEvent::MouseMove;
        sink.inject(move, QPointF(10, 10));
        sink.releaseAll();
        QTest::qWait(20); // a queued pointer move flushes into nothing
        QCOMPARE(log.size(), posted);
    }

    void keysArePostedInOrderWithTheModifierFlags()
    {
        Rig rig;
        rig.key(125, true); // Windows key: Command
        rig.key(46, true); // C
        rig.key(46, false);
        rig.key(125, false);
        QCOMPARE(rig.log.size(), 4);
        QCOMPARE(rig.log[0].keyCode, quint16(Key::Command));
        QCOMPARE(rig.log[1].keyCode, quint16(Key::ANSI_C));
        QCOMPARE(rig.log[1].flags, Flag::Command);
        QVERIFY(!rig.log[2].down);
        QCOMPARE(rig.log[3].keyCode, quint16(Key::Command));
        QCOMPARE(rig.log[3].flags, quint64(0));
    }

    void aBurstOfMovesIsOneEvent()
    {
        Rig rig;
        for (int i = 0; i < 50; ++i) rig.move(i, i);
        QCOMPARE(rig.log.size(), 0); // held back until the event loop turns
        QTRY_COMPARE(rig.log.size(), 1);
        QVERIFY(rig.log[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(rig.log[0].point, QPointF(49, 49)); // the last point wins
        QCOMPARE(rig.log[0].delta, QPointF(49, 49)); // and the movement adds up
        QTest::qWait(30);
        QCOMPARE(rig.log.size(), 1); // nothing more arrives later
    }

    void aClickIsNeverAheadOfItsMove()
    {
        Rig rig;
        rig.move(10, 10);
        rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
        // No event loop has run: the move must already be out, in front of the press.
        QCOMPARE(rig.log.size(), 2);
        QVERIFY(rig.log[0].kind == PlannedEvent::Kind::MouseMove);
        QVERIFY(rig.log[1].kind == PlannedEvent::Kind::MouseButton);
        QTest::qWait(30);
        QCOMPARE(rig.log.size(), 2);
        // A press at a place the pointer has not been: the planner's own move comes first as well.
        Rig second;
        second.mouse(QEvent::MouseButtonPress, 50, 60, Qt::LeftButton);
        QCOMPARE(second.log.size(), 2);
        QVERIFY(second.log[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(second.log[0].point, QPointF(50, 60));
    }

    void movesAfterAnEventStayAfterIt()
    {
        Rig rig;
        rig.move(1, 1);
        rig.mouse(QEvent::MouseButtonPress, 1, 1, Qt::LeftButton);
        rig.move(5, 5); // a drag now: not merged into the plain move that was already posted
        rig.mouse(QEvent::MouseButtonRelease, 5, 5, Qt::LeftButton);
        rig.move(9, 9);
        QTRY_COMPARE(rig.log.size(), 5);
        QVERIFY(rig.log[0].kind == PlannedEvent::Kind::MouseMove);
        QVERIFY(rig.log[1].kind == PlannedEvent::Kind::MouseButton && rig.log[1].down);
        QVERIFY(rig.log[2].kind == PlannedEvent::Kind::MouseDrag);
        QVERIFY(rig.log[3].kind == PlannedEvent::Kind::MouseButton && !rig.log[3].down);
        QVERIFY(rig.log[4].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(rig.log[4].point, QPointF(9, 9));
    }

    void keysAndPointerInputDoNotMixTheirReads()
    {
        Rig rig;
        rig.move(1, 1);
        QCOMPARE(rig.environment->reads, 0); // the Mac's state is read for keys only
        rig.key(30, true);
        QCOMPARE(rig.environment->reads, 1);
    }

    void releaseAllFlushesTheMoveThenReleasesButtonsThenKeys()
    {
        Rig rig;
        rig.key(29, true); // Control
        rig.mouse(QEvent::MouseButtonPress, 10, 10, Qt::LeftButton);
        rig.move(20, 20); // pending, a drag
        const qsizetype before = rig.log.size();
        rig.sink->releaseAll();
        QCOMPARE(rig.log.size(), before + 3);
        QVERIFY(rig.log[before].kind == PlannedEvent::Kind::MouseDrag); // the pending move first
        QVERIFY(rig.log[before + 1].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(!rig.log[before + 1].down);
        QCOMPARE(rig.log[before + 2].keyCode, quint16(Key::Control));
        QVERIFY(!rig.log[before + 2].down);
        QCOMPARE(rig.log[before + 2].flags, quint64(0));
        rig.sink->releaseAll();
        QCOMPARE(rig.log.size(), before + 3); // nothing left to release
        QTest::qWait(30);
        QCOMPARE(rig.log.size(), before + 3); // and the flush that was queued finds nothing
    }

    void destroyingTheSinkReleasesEverything()
    {
        QList<PlannedEvent> log;
        {
            auto environment = std::make_shared<FakeEnvironment>();
            PlannedInputSink sink(std::make_unique<RecordingPoster>(log), environment);
            Wire::Input input;
            input.type = Wire::Input::Type::Key;
            input.eventType = QEvent::KeyPress;
            input.nativeScanCode = 125;
            sink.inject(input, QPointF());
            QCOMPARE(log.size(), 1);
        }
        QCOMPARE(log.size(), 2);
        QCOMPARE(log[1].keyCode, quint16(Key::Command));
        QVERIFY(!log[1].down);
    }

    void aReleaseOfAHeldKeyStillGoesThroughAtTheLockScreenOnANonUsLayout()
    {
        LogCapture capture;
        Rig rig;
        rig.key(125, true);
        rig.environment->current = InputContext{true, false};
        rig.key(30, true); // refused
        rig.key(125, false); // passes
        QCOMPARE(rig.log.size(), 2);
        QVERIFY(!rig.log[1].down);
        QCOMPARE(rig.log[1].keyCode, quint16(Key::Command));
    }

    void refusalsAreLoggedOnceInAWhileWithoutTheKey()
    {
        LogCapture capture;
        Rig rig;
        rig.environment->current = InputContext{true, false};
        rig.key(30, true);
        rig.key(31, true);
        rig.now = 1000;
        rig.key(32, true);
        QCOMPARE(rig.log.size(), 0);
        QCOMPARE(g_messages.size(), 1); // the first at once; the next two are counted
        rig.now = 2500;
        rig.key(33, true);
        QCOMPARE(g_messages.size(), 2);
        QVERIFY2(g_messages[1].contains(QStringLiteral("3 event(s) since the last line")), qPrintable(g_messages[1]));
        QVERIFY(g_messages[0].contains(QStringLiteral("1 event(s) since the last line")));
        // Another kind of refusal has its own counter.
        rig.environment->current = InputContext{false, true};
        rig.key(4000, true); // no Mac key
        QCOMPARE(g_messages.size(), 3);
        QVERIFY(g_messages[2].startsWith(QStringLiteral("Key input dropped")));
    }

    void logLinesNeverContainTheInput()
    {
        LogCapture capture;
        Rig rig;
        const QRegularExpression refusal(QStringLiteral("^(Key input refused|Text input refused|Key input dropped|Input dropped): [A-Za-z. ]+; "
                                                        "secure input (on|off); [0-9]+ event\\(s\\) since the last line$"));
        const QRegularExpression typing(QStringLiteral("^Keyboard input while the Mac is locked; secure input (on|off)$"));
        const auto step = [&] { rig.now += 3000; }; // past the throttle: every refusal below makes a line
        rig.environment->current = InputContext{true, false};
        rig.text(0xDF); // sharp s
        step();
        rig.key(0x1E, true);
        step();
        rig.environment->current = InputContext{true, true};
        rig.text(0xDF); // Unicode text at the lock screen on a U.S. layout
        step();
        rig.key(30, true); // typed: posts, and notes it once
        rig.environment->current = InputContext{false, true};
        rig.key(4000, true);
        step();
        Wire::Input relative;
        relative.type = Wire::Input::Type::RelativePointer;
        relative.eventType = QEvent::MouseMove;
        rig.sink->inject(relative, QPointF(3, 4));
        QVERIFY(g_messages.size() >= 5);
        for (const QString &message : std::as_const(g_messages)) {
            QVERIFY2(refusal.match(message).hasMatch() || typing.match(message).hasMatch(), qPrintable(message));
            QVERIFY(!message.contains(QChar(0xDF)));
        }
    }

    void typingAtTheLockScreenIsNotedOncePerLock()
    {
        LogCapture capture;
        Rig rig;
        rig.environment->secure = true;
        rig.environment->current = InputContext{true, true};
        rig.text('a');
        rig.text('b');
        QCOMPARE(g_messages.size(), 1);
        QCOMPARE(g_messages[0], QStringLiteral("Keyboard input while the Mac is locked; secure input on"));
        rig.environment->current = InputContext{false, true};
        rig.text('c'); // unlocked again
        rig.environment->current = InputContext{true, true};
        rig.environment->secure = false;
        rig.text('d');
        QCOMPARE(g_messages.size(), 2);
        QCOMPARE(g_messages[1], QStringLiteral("Keyboard input while the Mac is locked; secure input off"));
    }

    void aMediaKeyIsPostedAsASystemKeyAndReleasedWhenTheSinkGoes()
    {
        QList<PlannedEvent> log;
        {
            PlannedInputSink sink(std::make_unique<RecordingPoster>(log), std::make_shared<FakeEnvironment>());
            Wire::Input input;
            input.type = Wire::Input::Type::Key;
            input.eventType = QEvent::KeyPress;
            input.nativeScanCode = 114; // volume down
            sink.inject(input, QPointF());
            QCOMPARE(log.size(), 1);
            QVERIFY(log[0].kind == PlannedEvent::Kind::MediaKey);
            QCOMPARE(log[0].mediaKey, MacKeymap::Media::SoundDown);
            QVERIFY(log[0].down);
        }
        QCOMPARE(log.size(), 2); // a held system key is let go too
        QVERIFY(log[1].kind == PlannedEvent::Kind::MediaKey);
        QVERIFY(!log[1].down);
    }

    void onlyTheTwoUsLayoutsAreUs()
    {
        QVERIFY(isUsLayoutId(QStringLiteral("com.apple.keylayout.US")));
        QVERIFY(isUsLayoutId(QStringLiteral("com.apple.keylayout.ABC")));
        QVERIFY(!isUsLayoutId(QStringLiteral("com.apple.keylayout.USInternational-PC")));
        QVERIFY(!isUsLayoutId(QStringLiteral("com.apple.keylayout.German")));
        QVERIFY(!isUsLayoutId(QString()));
    }
};

QTEST_GUILESS_MAIN(MacPlannedInputSinkTest)
#include "MacPlannedInputSinkTest.moc"
