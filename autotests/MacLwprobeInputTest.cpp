// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B.
// The pure parts of the login-window input helper path: frame encoding, mapping, selection, rate limits.
#include <QTest>

#include "LwprobeInputProtocol.h"

using namespace KRdp;
using namespace KRdp::LwprobeInput;

class MacLwprobeInputTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void frameRoundTrip_data()
    {
        QTest::addColumn<quint8>("type");
        QTest::addColumn<bool>("down");
        QTest::addColumn<quint8>("button");
        QTest::addColumn<quint16>("keyCode");
        QTest::addColumn<quint32>("flags");
        QTest::addColumn<qint32>("x");
        QTest::addColumn<qint32>("y");
        QTest::newRow("key down") << quint8(1) << true << quint8(0) << quint16(36) << 0x20000u << 0 << 0;
        QTest::newRow("key up, high code") << quint8(1) << false << quint8(0) << quint16(0xfffe) << 0u << 0 << 0;
        QTest::newRow("pointer negative") << quint8(2) << false << quint8(0) << quint16(0) << 0u << -20 << 1079;
        QTest::newRow("right button") << quint8(3) << true << quint8(1) << quint16(0) << 0x100000u << 640 << 360;
        QTest::newRow("scroll") << quint8(4) << false << quint8(0) << quint16(0) << 0u << -5 << 120;
        QTest::newRow("all flag bits") << quint8(1) << true << quint8(0) << quint16(1) << 0xffffffffu << 0 << 0;
    }
    void frameRoundTrip()
    {
        QFETCH(quint8, type);
        QFETCH(bool, down);
        QFETCH(quint8, button);
        QFETCH(quint16, keyCode);
        QFETCH(quint32, flags);
        QFETCH(qint32, x);
        QFETCH(qint32, y);
        Message message;
        message.type = Message::Type(type);
        message.down = down;
        message.button = button;
        message.keyCode = keyCode;
        message.flags = flags;
        message.x = x;
        message.y = y;
        const QByteArray frame = encode(message);
        QCOMPARE(frame.size(), FrameSize);
        const auto decoded = decode(frame);
        QVERIFY(decoded.has_value());
        QCOMPARE(*decoded, message);
    }

    void aFixedFrameIsLittleEndian()
    {
        Message message;
        message.type = Message::Type::Key;
        message.down = true;
        message.keyCode = 0x0124;
        message.flags = 0x00020000;
        const QByteArray frame = encode(message);
        QCOMPARE(frame.toHex(), QByteArray("a501010024010000" "00000200" "00000000" "00000000"));
    }

    void badFramesAreRefused()
    {
        Message message;
        message.type = Message::Type::Key;
        const QByteArray good = encode(message);
        QVERIFY(decode(good).has_value());
        QVERIFY(!decode({}).has_value());
        QVERIFY(!decode(good.left(FrameSize - 1)).has_value());
        QVERIFY(!decode(good + QByteArray(1, '\0')).has_value());
        const auto changed = [&](int index, char value) {
            QByteArray copy = good;
            copy[index] = value;
            return decode(copy).has_value();
        };
        QVERIFY(!changed(0, char(0xA4))); // magic
        QVERIFY(!changed(1, 0)); // type below the range
        QVERIFY(!changed(1, 5)); // type above the range
        QVERIFY(!changed(2, 2)); // down is 0 or 1
        QVERIFY(!changed(3, 2)); // only the left and right button
        QVERIFY(!changed(6, 1)); // padding is zero
        QVERIFY(!changed(7, 1));
    }

    void plannedEventsBecomeRequests()
    {
        PlannedEvent key;
        key.kind = PlannedEvent::Kind::Key;
        key.keyCode = 36;
        key.down = true;
        key.flags = 0x20000;
        auto message = fromPlanned(key);
        QVERIFY(message);
        QCOMPARE(message->type, Message::Type::Key);
        QCOMPARE(message->keyCode, quint16(36));
        QVERIFY(message->down);
        QCOMPARE(message->flags, 0x20000u);

        PlannedEvent move;
        move.kind = PlannedEvent::Kind::MouseMove;
        move.point = QPointF(100.6, 200.4);
        message = fromPlanned(move);
        QVERIFY(message);
        QCOMPARE(message->type, Message::Type::Pointer);
        QCOMPARE(message->x, 101);
        QCOMPARE(message->y, 200);
        move.kind = PlannedEvent::Kind::MouseDrag;
        message = fromPlanned(move);
        QVERIFY(message);
        QCOMPARE(message->type, Message::Type::Pointer);

        PlannedEvent button;
        button.kind = PlannedEvent::Kind::MouseButton;
        button.point = QPointF(5, 6);
        button.button = 1;
        button.down = true;
        message = fromPlanned(button);
        QVERIFY(message);
        QCOMPARE(message->type, Message::Type::Button);
        QCOMPARE(message->button, quint8(1));
        QCOMPARE(message->x, 5);
        QCOMPARE(message->keyCode, quint16(1)); // click state
        button.clickState = 2;
        QCOMPARE(fromPlanned(button)->keyCode, quint16(2));
        button.clickState = 9;
        QCOMPARE(fromPlanned(button)->keyCode, quint16(3));
        button.clickState = 0;
        QCOMPARE(fromPlanned(button)->keyCode, quint16(1));
        button.clickState = 1;
        button.button = 2; // middle: not posted on this path
        QVERIFY(!fromPlanned(button));

        PlannedEvent scroll;
        scroll.kind = PlannedEvent::Kind::Scroll;
        scroll.scrollX = -3;
        scroll.scrollY = 40;
        message = fromPlanned(scroll);
        QVERIFY(message);
        QCOMPARE(message->type, Message::Type::Scroll);
        QCOMPARE(message->x, -3);
        QCOMPARE(message->y, 40);

        PlannedEvent text;
        text.kind = PlannedEvent::Kind::Text;
        text.text = QStringLiteral("x");
        QVERIFY(!fromPlanned(text));
        PlannedEvent media;
        media.kind = PlannedEvent::Kind::MediaKey;
        QVERIFY(!fromPlanned(media));
    }

    void modifierKeys()
    {
        for (const quint16 code : {54, 55, 56, 57, 58, 59, 60, 61, 62}) QVERIFY2(isModifierKeyCode(code), qPrintable(QString::number(code)));
        for (const quint16 code : {0, 36, 49, 51, 53, 63, 100}) QVERIFY2(!isModifierKeyCode(code), qPrintable(QString::number(code)));
    }

    void theHelperIsChosenOnlyForARootWorkerAtTheLoginWindowWithTheSwitch_data()
    {
        QTest::addColumn<bool>("on");
        QTest::addColumn<uint>("euid");
        QTest::addColumn<QString>("user");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("expected");
        QTest::newRow("all conditions, empty name") << true << 0u << QString() << 0u << true;
        QTest::newRow("all conditions, loginwindow") << true << 0u << QStringLiteral("loginwindow") << 0u << true;
        QTest::newRow("switch off") << false << 0u << QString() << 0u << false;
        QTest::newRow("not root") << true << 501u << QString() << 0u << false;
        QTest::newRow("a user is signed in") << true << 0u << QStringLiteral("westers") << 501u << false;
        QTest::newRow("user name, console uid 0") << true << 0u << QStringLiteral("westers") << 0u << false;
        QTest::newRow("no name, user uid") << true << 0u << QString() << 501u << false;
    }
    void theHelperIsChosenOnlyForARootWorkerAtTheLoginWindowWithTheSwitch()
    {
        QFETCH(bool, on);
        QFETCH(uint, euid);
        QFETCH(QString, user);
        QFETCH(uint, uid);
        QFETCH(bool, expected);
        QCOMPARE(useLoginWindowHelper(on, euid, user, uid), expected);
    }

    void theSwitchOfThisProcessIsOff()
    {
        QVERIFY(!LwprobeRoute::enabled());
        // The real selection of a test process (no switch) can therefore never choose the helper.
        QVERIFY(!useLoginWindowHelper(LwprobeRoute::enabled(), 0, QString(), 0));
    }

    void throttle()
    {
        Throttle limit(5000);
        QVERIFY(limit.allow(0)); // the first is always allowed, even at time 0
        QVERIFY(!limit.allow(1));
        QVERIFY(!limit.allow(4999));
        QVERIFY(limit.allow(5000));
        QVERIFY(!limit.allow(9999));
        QVERIFY(limit.allow(10000));
        QCOMPARE(RestartIntervalMs, qint64(5000));
    }
};

QTEST_GUILESS_MAIN(MacLwprobeInputTest)
#include "MacLwprobeInputTest.moc"
