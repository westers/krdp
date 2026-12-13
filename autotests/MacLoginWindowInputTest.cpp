// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The pure parts of the login-window input helper path: frame encoding, mapping, answers, held input, console check, rate limits.
#include <QTest>

#include <limits>

#include "LoginWindowInputProtocol.h"

using namespace KRdp;
using namespace KRdp::LoginWindowInput;

class MacLoginWindowInputTest : public QObject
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

    void answersAreOneByteAndDistinct()
    {
        QVERIFY(AckByte != NackByte);
        QCOMPARE(AckTimeoutMs, 400);
        QCOMPARE(ConsoleCheckMs, 100);
    }

    void clampToInt16_data()
    {
        QTest::addColumn<qint32>("in");
        QTest::addColumn<qint16>("out");
        QTest::newRow("zero") << 0 << qint16(0);
        QTest::newRow("small negative") << -5 << qint16(-5);
        QTest::newRow("max") << 32767 << qint16(32767);
        QTest::newRow("one over max") << 32768 << qint16(32767);
        QTest::newRow("far over max") << 40000 << qint16(32767);
        QTest::newRow("int max") << std::numeric_limits<qint32>::max() << qint16(32767);
        QTest::newRow("min") << -32768 << qint16(-32768);
        QTest::newRow("one under min") << -32769 << qint16(-32768);
        QTest::newRow("far under min") << -40000 << qint16(-32768);
        QTest::newRow("int min") << std::numeric_limits<qint32>::min() << qint16(-32768);
    }
    void clampToInt16()
    {
        QFETCH(qint32, in);
        QFETCH(qint16, out);
        QCOMPARE(LoginWindowInput::clampToInt16(in), out);
    }

    static Message keyEvent(quint16 code, bool down)
    {
        Message m;
        m.type = Message::Type::Key;
        m.down = down;
        m.keyCode = code;
        return m;
    }
    static Message buttonEvent(quint8 button, bool down, qint32 x, qint32 y)
    {
        Message m;
        m.type = Message::Type::Button;
        m.down = down;
        m.button = button;
        m.keyCode = 1;
        m.x = x;
        m.y = y;
        return m;
    }

    void heldInputRemembersWhatIsDownAndReleasesNewestFirst()
    {
        HeldInput held;
        QVERIFY(held.empty());
        QVERIFY(held.releases().empty());
        held.note(keyEvent(56, true)); // a modifier (synthetic codes throughout)
        held.note(keyEvent(10, true));
        held.note(keyEvent(11, true));
        held.note(keyEvent(10, false)); // released normally
        held.note(buttonEvent(0, true, 10, 20));
        Message move;
        move.type = Message::Type::Pointer;
        move.x = 30;
        move.y = 40;
        held.note(move);
        QVERIFY(!held.empty());
        const auto releases = held.releases();
        QCOMPARE(int(releases.size()), 3);
        QCOMPARE(releases[0].type, Message::Type::Button); // buttons first, at the last pointer position
        QCOMPARE(releases[0].button, quint8(0));
        QVERIFY(!releases[0].down);
        QCOMPARE(releases[0].x, 30);
        QCOMPARE(releases[0].y, 40);
        QCOMPARE(releases[1].type, Message::Type::Key); // then keys, newest first
        QCOMPARE(releases[1].keyCode, quint16(11));
        QVERIFY(!releases[1].down);
        QCOMPARE(releases[2].keyCode, quint16(56));
        QVERIFY(!releases[2].down);
        QCOMPARE(releases[2].flags, 0u); // every release carries no modifier flags
        QCOMPARE(releases[1].flags, 0u);
        held.clear();
        QVERIFY(held.empty());
        QVERIFY(held.releases().empty());
    }

    void aKeyPressedTwiceIsReleasedOnce()
    {
        HeldInput held;
        held.note(keyEvent(10, true));
        held.note(keyEvent(10, true));
        QCOMPARE(int(held.releases().size()), 1);
        held.note(keyEvent(10, false));
        QVERIFY(held.empty());
    }

    void anUpWithoutADownReleasesNothing()
    {
        HeldInput held;
        held.note(keyEvent(10, false));
        held.note(buttonEvent(1, false, 5, 6));
        QVERIFY(held.empty());
        QVERIFY(held.releases().empty());
        held.note(keyEvent(11, true));
        held.note(keyEvent(10, false)); // an up for another key does not release this one
        QCOMPARE(int(held.releases().size()), 1);
        QCOMPARE(held.releases()[0].keyCode, quint16(11));
    }

    void bothButtonsAreTrackedAndScrollChangesNothing()
    {
        HeldInput held;
        held.note(buttonEvent(0, true, 1, 2));
        held.note(buttonEvent(1, true, 3, 4));
        Message scroll;
        scroll.type = Message::Type::Scroll;
        scroll.x = 7;
        scroll.y = 9;
        held.note(scroll);
        held.note(buttonEvent(0, false, 3, 4));
        const auto releases = held.releases();
        QCOMPARE(int(releases.size()), 1);
        QCOMPARE(releases[0].button, quint8(1));
        QCOMPARE(releases[0].x, 3);
        QCOMPARE(releases[0].y, 4);
    }

    void everyKeyStillDownIsReleasedWhateverTheOrderOfEvents()
    {
        // Brute force over sequences of down/up for three synthetic keys: after any sequence, the releases are exactly the keys
        // whose last event was a down, each once.
        const quint16 keys[3] = {20, 21, 22};
        for (int sequence = 0; sequence < 6 * 6 * 6 * 6; ++sequence) {
            HeldInput held;
            bool down[3] = {false, false, false};
            int rest = sequence;
            for (int step = 0; step < 4; ++step) {
                const int choice = rest % 6;
                rest /= 6;
                const int key = choice / 2;
                const bool isDown = (choice % 2) == 0;
                held.note(keyEvent(keys[key], isDown));
                down[key] = isDown;
            }
            const auto releases = held.releases();
            int expected = 0;
            for (const bool d : down) expected += d ? 1 : 0;
            QVERIFY2(int(releases.size()) == expected, "release count differs from the keys still down");
            for (const Message &up : releases) {
                QVERIFY(!up.down);
                int index = -1;
                for (int i = 0; i < 3; ++i) if (keys[i] == up.keyCode) index = i;
                QVERIFY2(index >= 0 && down[index], "a release for a key that is not down");
                down[index] = false; // each once
            }
            for (const bool d : down) QVERIFY2(!d, "a key still down has no release");
        }
    }

    void theLoginWindowIsStillOnTheConsoleOnlyWhenTwoSignalsAgree_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("haveSession");
        QTest::addColumn<bool>("onConsole");
        QTest::addColumn<bool>("loginDone");
        QTest::addColumn<bool>("haveUid");
        QTest::addColumn<bool>("haveGid");
        QTest::addColumn<bool>("expected");
        QTest::newRow("login window") << "loginwindow" << 0u << true << true << false << true << true << true;
        QTest::newRow("empty name") << "" << 0u << true << true << false << true << true << true;
        QTest::newRow("a user signed in") << "someuser" << 501u << true << true << true << true << true << false;
        QTest::newRow("name says login window, session says login done") << "loginwindow" << 0u << true << true << true << true << true << false;
        QTest::newRow("name says user, session says login window") << "someuser" << 501u << true << true << false << true << true << false;
        QTest::newRow("name says a user with uid 0") << "someuser" << 0u << true << true << false << true << true << false;
        QTest::newRow("empty name, user uid") << "" << 501u << true << true << false << true << true << false;
        QTest::newRow("no session entry") << "loginwindow" << 0u << false << false << false << false << false << false;
        QTest::newRow("session not on console") << "loginwindow" << 0u << true << false << false << true << true << false;
        QTest::newRow("session uid key missing") << "loginwindow" << 0u << true << true << false << false << true << false;
        QTest::newRow("session gid key missing") << "loginwindow" << 0u << true << true << false << true << false << false;
        QTest::newRow("both id keys missing") << "" << 0u << true << true << false << false << false << false;
    }
    void theLoginWindowIsStillOnTheConsoleOnlyWhenTwoSignalsAgree()
    {
        QFETCH(QString, name);
        QFETCH(uint, uid);
        QFETCH(bool, haveSession);
        QFETCH(bool, onConsole);
        QFETCH(bool, loginDone);
        QFETCH(bool, haveUid);
        QFETCH(bool, haveGid);
        QFETCH(bool, expected);
        ConsoleView view;
        view.scName = name;
        view.scUid = uid;
        if (haveSession) {
            ConsoleSessionEntry entry;
            entry.onConsole = onConsole;
            entry.loginDone = loginDone;
            if (haveUid) entry.uid = 88;
            if (haveGid) entry.gid = 88;
            view.session = entry;
        }
        QCOMPARE(loginWindowStillOnConsole(view), expected);
    }

    void aSessionIdOutsideTheRangeIsNotTheLoginWindow()
    {
        ConsoleView view;
        ConsoleSessionEntry entry;
        entry.onConsole = true;
        entry.uid = 88;
        entry.gid = 70000;
        view.session = entry;
        QVERIFY(!loginWindowStillOnConsole(view));
        view.session->gid = 88;
        QVERIFY(loginWindowStillOnConsole(view));
        view.session->uid = -1;
        QVERIFY(!loginWindowStillOnConsole(view));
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

QTEST_GUILESS_MAIN(MacLoginWindowInputTest)
#include "MacLoginWindowInputTest.moc"
