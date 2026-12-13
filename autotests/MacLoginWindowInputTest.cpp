// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The pure parts of the login-window input helper path: frame encoding, mapping, answers, held input, console check, rate limits.
#include <QTest>

#include <limits>

#include "LoginWindowGate.h"
#include "LoginWindowInputLoop.h"
#include "LoginWindowInputProtocol.h"

using namespace KRdp;
using namespace KRdp::LoginWindowInput;

namespace
{
KRdp::LoginWindowInput::ConsoleView loginWindowView()
{
    KRdp::LoginWindowInput::ConsoleView view;
    view.storeReadable = true;
    view.scName = QString();
    view.scUid = 0;
    KRdp::ConsoleSessionEntry entry;
    entry.onConsole = true;
    entry.uid = 88;
    entry.gid = 88;
    entry.loginDone = false;
    view.session = entry;
    view.windowServerUid = 88;
    return view;
}
}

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
        // loginDone: 0 = key present and false, 1 = present and true, 2 = key missing or not a boolean
        QTest::addColumn<QString>("name");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("storeReadable");
        QTest::addColumn<bool>("haveSession");
        QTest::addColumn<bool>("onConsole");
        QTest::addColumn<int>("loginDone");
        QTest::addColumn<bool>("haveUid");
        QTest::addColumn<bool>("haveGid");
        QTest::addColumn<bool>("expected");
        const auto row = [](const char *label, const char *name, uint uid, bool readable, bool session, bool onConsole, int done, bool haveUid, bool haveGid, bool expected) {
            QTest::newRow(label) << QString::fromLatin1(name) << uid << readable << session << onConsole << done << haveUid << haveGid << expected;
        };
        row("login window", "loginwindow", 0, true, true, true, 0, true, true, true);
        row("empty name", "", 0, true, true, true, 0, true, true, true);
        row("a user signed in", "someuser", 501, true, true, true, 1, true, true, false);
        row("name says login window, session says login done", "loginwindow", 0, true, true, true, 1, true, true, false);
        row("name says user, session says login window", "someuser", 501, true, true, true, 0, true, true, false);
        row("name says a user with uid 0", "someuser", 0, true, true, true, 0, true, true, false);
        row("root named user", "root", 0, true, true, true, 0, true, true, false);
        row("empty name, user uid", "", 501, true, true, true, 0, true, true, false);
        row("no session entry", "loginwindow", 0, true, false, false, 2, false, false, false);
        row("session not on console", "loginwindow", 0, true, true, false, 0, true, true, false);
        row("session uid key missing", "loginwindow", 0, true, true, true, 0, false, true, false);
        row("session gid key missing", "loginwindow", 0, true, true, true, 0, true, false, false);
        row("both id keys missing", "", 0, true, true, true, 0, false, false, false);
        row("login-done key missing or not a boolean", "loginwindow", 0, true, true, true, 2, true, true, false);
        row("login-done key true", "", 0, true, true, true, 1, true, true, false);
        row("store read failed, defaults look like the login window", "", 0, false, true, true, 0, true, true, false);
        row("store read failed and no session", "", 0, false, false, false, 2, false, false, false);
    }
    void theLoginWindowIsStillOnTheConsoleOnlyWhenTwoSignalsAgree()
    {
        QFETCH(QString, name);
        QFETCH(uint, uid);
        QFETCH(bool, storeReadable);
        QFETCH(bool, haveSession);
        QFETCH(bool, onConsole);
        QFETCH(int, loginDone);
        QFETCH(bool, haveUid);
        QFETCH(bool, haveGid);
        QFETCH(bool, expected);
        ConsoleView view;
        view.scName = name;
        view.scUid = uid;
        view.storeReadable = storeReadable;
        view.windowServerUid = 88;
        if (haveSession) {
            ConsoleSessionEntry entry;
            entry.onConsole = onConsole;
            if (loginDone != 2) entry.loginDone = loginDone == 1;
            if (haveUid) entry.uid = 88;
            if (haveGid) entry.gid = 88;
            view.session = entry;
        }
        QCOMPARE(loginWindowStillOnConsole(view), expected);
    }

    void aViewNobodyFilledInIsNotTheLoginWindow()
    {
        QVERIFY(!loginWindowStillOnConsole(ConsoleView{}));
    }

    // ---- final fix wave, B1/B2 ----

    void theStoreAnswerIsReadableOnlyForOkAndNoKey_data()
    {
        QTest::addColumn<bool>("succeeded");
        QTest::addColumn<int>("error");
        QTest::addColumn<bool>("expected");
        // The codes passed in below are stand-ins for kSCStatusOK (0) and kSCStatusNoKey (1003); the mapping must not depend on their values.
        QTest::newRow("a name came back, whatever the error") << true << 9999 << true;
        QTest::newRow("no name, no error") << false << 0 << true;
        QTest::newRow("no name, no key (nobody signed in)") << false << 1003 << true;
        QTest::newRow("access error") << false << 1001 << false;
        QTest::newRow("no store server") << false << 1002 << false;
        QTest::newRow("a failed call") << false << 1004 << false;
        QTest::newRow("an unknown error code") << false << 424242 << false;
        QTest::newRow("a negative code") << false << -1 << false;
    }
    void theStoreAnswerIsReadableOnlyForOkAndNoKey()
    {
        QFETCH(bool, succeeded);
        QFETCH(int, error);
        QFETCH(bool, expected);
        QCOMPARE(storeAnswerReadable(succeeded, error, 0, 1003), expected);
    }

    void theRegistryEntryMustBeTheLoginWindowsOwn_data()
    {
        QTest::addColumn<int>("uid"); // -1: the key is missing
        QTest::addColumn<int>("windowServerUid"); // -1: the account did not resolve
        QTest::addColumn<bool>("expected");
        QTest::newRow("root after a logout") << 0 << 88 << true;
        QTest::newRow("_windowserver on a fresh boot") << 88 << 88 << true;
        QTest::newRow("a user during sign-in") << 501 << 88 << false;
        QTest::newRow("no uid") << -1 << 88 << false;
        QTest::newRow("88 when _windowserver did not resolve") << 88 << -1 << false;
        QTest::newRow("root when _windowserver did not resolve") << 0 << -1 << true;
        QTest::newRow("another uid") << 89 << 88 << false;
        QTest::newRow("a resolved _windowserver of root can not widen it") << 501 << 0 << false;
    }
    void theRegistryEntryMustBeTheLoginWindowsOwn()
    {
        QFETCH(int, uid);
        QFETCH(int, windowServerUid);
        QFETCH(bool, expected);
        ConsoleView view = loginWindowView();
        view.session->uid = uid < 0 ? std::optional<qint64>() : std::optional<qint64>(uid);
        view.windowServerUid = windowServerUid < 0 ? std::optional<qint64>() : std::optional<qint64>(windowServerUid);
        QCOMPARE(loginWindowStillOnConsole(view), expected);
        QCOMPARE(loginWindowGate(view, std::nullopt) == LoginWindowGate::Go, expected);
    }

    void aUsersSigningInEntryWithLoginDoneNoIsNotTheLoginWindow()
    {
        ConsoleView view = loginWindowView();
        view.session->uid = 501;
        view.session->gid = 20;
        // The store still says "nobody" for a moment; the registry has the user's own entry with loginDone=No.
        QVERIFY(!loginWindowStillOnConsole(view));
    }

    void thePrologueRefusesToDropWhenTheConsoleMoved()
    {
        int drops = 0;
        QStringList log;
        const auto drop = [&drops] { ++drops; return 0; };
        const auto note = [&log](const QString &line) { log << line; };
        QCOMPARE(helperPrologue([] { return false; }, drop, note), int(ExitConsoleChanged));
        QCOMPARE(drops, 0);
        QCOMPARE(int(log.size()), 1);
        QCOMPARE(helperPrologue([] { return true; }, drop, note), 0);
        QCOMPARE(drops, 1);
        QCOMPARE(helperPrologue([] { return true; }, [] { return int(ExitDropUnverified); }, note), int(ExitDropUnverified)); // the drop's own code passes through
    }

    void aFailureStreakIsLoggedOnceAtThreeAndOnceMoreOnRecovery()
    {
        FailureStreak streak;
        QVERIFY(streak.noteFailure(QStringLiteral("exit 10")).isEmpty());
        QVERIFY(streak.noteFailure(QStringLiteral("exit 10")).isEmpty());
        const QString line = streak.noteFailure(QStringLiteral("exit 10"));
        QVERIFY2(line.contains(QStringLiteral("3 times")) && line.contains(QStringLiteral("exit 10")), qPrintable(line));
        QVERIFY(streak.noteFailure(QStringLiteral("exit 10")).isEmpty()); // the fourth and every later one are quiet
        QVERIFY(streak.noteFailure(QStringLiteral("signal 9")).isEmpty());
        const QString back = streak.noteSuccess();
        QVERIFY2(back.contains(QStringLiteral("works again")) && back.contains(QStringLiteral("5")), qPrintable(back));
        QVERIFY(streak.noteSuccess().isEmpty());
        // A short streak that ends before three is never reported, nor is its recovery.
        QVERIFY(streak.noteFailure(QStringLiteral("x")).isEmpty());
        QVERIFY(streak.noteSuccess().isEmpty());
        QVERIFY(streak.noteFailure(QStringLiteral("x")).isEmpty());
        QVERIFY(streak.noteFailure(QStringLiteral("x")).isEmpty()); // the count started again after the success
    }

    void theRestartBackoffGrowsFiveTenThirtyAndResets()
    {
        RestartBackoff backoff;
        QCOMPARE(backoff.intervalMs(), qint64(5000));
        backoff.noteFailure();
        QCOMPARE(backoff.intervalMs(), qint64(5000));
        backoff.noteFailure();
        QCOMPARE(backoff.intervalMs(), qint64(10000));
        backoff.noteFailure();
        QCOMPARE(backoff.intervalMs(), qint64(30000));
        for (int i = 0; i < 50; ++i) backoff.noteFailure();
        QCOMPARE(backoff.intervalMs(), qint64(30000)); // steady
        backoff.reset();
        QCOMPARE(backoff.intervalMs(), qint64(5000));
    }

    void aCountedThrottleSaysHowManyHappenedSinceTheLastLine()
    {
        CountedThrottle throttle(5000);
        QCOMPARE(throttle.note(100), 1);
        QCOMPARE(throttle.note(200), 0);
        QCOMPARE(throttle.note(4000), 0);
        QCOMPARE(throttle.note(5100), 3); // the two held back and this one
        QCOMPARE(throttle.note(5200), 0);
        QCOMPARE(throttle.note(10100), 2);
    }

    void anUnnotedDownYieldsNoRelease()
    {
        HeldInput held; // the caller notes a down only after the helper acknowledged it
        QVERIFY(held.empty());
        QVERIFY(held.releases().empty());
    }

    void buttonsAndKeysReleaseInOrder()
    {
        HeldInput held;
        held.note(keyEvent(20, true));
        held.note(buttonEvent(1, true, 8, 9));
        held.note(buttonEvent(0, true, 8, 9));
        held.note(keyEvent(21, true));
        const auto releases = held.releases();
        QCOMPARE(int(releases.size()), 4);
        QCOMPARE(releases[0].type, Message::Type::Button);
        QCOMPARE(releases[0].button, quint8(0));
        QCOMPARE(releases[1].type, Message::Type::Button);
        QCOMPARE(releases[1].button, quint8(1));
        QCOMPARE(releases[2].keyCode, quint16(21));
        QCOMPARE(releases[3].keyCode, quint16(20));
    }

    void aSessionIdOutsideTheRangeIsNotTheLoginWindow()
    {
        ConsoleView view;
        view.storeReadable = true;
        view.windowServerUid = 88;
        ConsoleSessionEntry entry;
        entry.onConsole = true;
        entry.loginDone = false;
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

    // ---- the login-window worker's gate ----
    void theLoginWindowOnTheConsoleWithDisplaysGoes()
    {
        QCOMPARE(KRdp::loginWindowGate(loginWindowView(), std::nullopt), KRdp::LoginWindowGate::Go);
        QCOMPARE(KRdp::loginWindowGate(loginWindowView(), 1u), KRdp::LoginWindowGate::Go);
    }
    void noDisplaysIsItsOwnAnswerOnlyWhenAsked()
    {
        QCOMPARE(KRdp::loginWindowGate(loginWindowView(), 0u), KRdp::LoginWindowGate::NoDisplays);
        QCOMPARE(KRdp::loginWindowGate(loginWindowView(), std::nullopt), KRdp::LoginWindowGate::Go);
        // No display means the worker waits (it never exits for it): the only exit code of the mode is the clean 0.
        QCOMPARE(KRdp::LoginWindowExit::UserOwnsConsole, 0);
    }
    void displaysAreNotReadUntilTheConsoleSaysGo()
    {
        int displayReads = 0;
        const auto displays = [&displayReads] { ++displayReads; return 0u; };
        KRdp::LoginWindowInput::ConsoleView user = loginWindowView();
        user.scName = QStringLiteral("alice");
        user.scUid = 501;
        user.session->loginDone = true; // both signals say a user
        // Wait (console unreadable) and UserOwnsConsole: no display read at all, even when asked.
        KRdp::LoginWindowInput::ConsoleView unreadable = loginWindowView();
        unreadable.storeReadable = false;
        unreadable.session.reset();
        QCOMPARE(KRdp::loginWindowGateLazy([&] { return unreadable; }, displays, true), KRdp::LoginWindowGate::Wait);
        QCOMPARE(KRdp::loginWindowGateLazy([&] { return user; }, displays, true), KRdp::LoginWindowGate::UserOwnsConsole);
        QCOMPARE(displayReads, 0);
        // Go and not asked: still no display read.
        QCOMPARE(KRdp::loginWindowGateLazy([&] { return loginWindowView(); }, displays, false), KRdp::LoginWindowGate::Go);
        QCOMPARE(displayReads, 0);
        // Go and asked: exactly one read, and zero displays means wait for one.
        QCOMPARE(KRdp::loginWindowGateLazy([&] { return loginWindowView(); }, displays, true), KRdp::LoginWindowGate::NoDisplays);
        QCOMPARE(displayReads, 1);
        QCOMPARE(KRdp::loginWindowGateLazy([&] { return loginWindowView(); }, [] { return 2u; }, true), KRdp::LoginWindowGate::Go);
    }
    void aUserOnTheConsoleIsNeverTheLoginWindow()
    {
        KRdp::LoginWindowInput::ConsoleView byStore = loginWindowView();
        byStore.scName = QStringLiteral("steve");
        byStore.scUid = 501;
        // One signal alone is not enough to end the worker for good: Wait (still no greeting, no capture, no input).
        QCOMPARE(KRdp::loginWindowGate(byStore, 1u), KRdp::LoginWindowGate::Wait);
        KRdp::LoginWindowInput::ConsoleView byRegistry = loginWindowView();
        byRegistry.session->loginDone = true;
        QCOMPARE(KRdp::loginWindowGate(byRegistry, 1u), KRdp::LoginWindowGate::Wait);
        KRdp::LoginWindowInput::ConsoleView both = byStore;
        both.session->loginDone = true;
        QCOMPARE(KRdp::loginWindowGate(both, 1u), KRdp::LoginWindowGate::UserOwnsConsole);
    }
    void anUnreadableOrMissingConsoleWaits()
    {
        KRdp::LoginWindowInput::ConsoleView unreadable = loginWindowView();
        unreadable.storeReadable = false;
        QCOMPARE(KRdp::loginWindowGate(unreadable, 1u), KRdp::LoginWindowGate::Wait);
        KRdp::LoginWindowInput::ConsoleView none = loginWindowView();
        none.session.reset();
        QCOMPARE(KRdp::loginWindowGate(none, 1u), KRdp::LoginWindowGate::Wait);
        QCOMPARE(KRdp::loginWindowGate(KRdp::LoginWindowInput::ConsoleView{}, 1u), KRdp::LoginWindowGate::Wait);
    }
};


QTEST_GUILESS_MAIN(MacLoginWindowInputTest)
#include "MacLoginWindowInputTest.moc"
