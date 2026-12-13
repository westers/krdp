// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "InputSourceChoice.h"

class MacInputSourceChoiceTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void onlyCaptureSelectsRealInput()
    {
        QVERIFY(KRdp::usesRealInput(QStringLiteral("capture")));
        for (const QString &name : {QStringLiteral("testpattern"), QStringLiteral("fake"), QStringLiteral("Capture"), QStringLiteral("capture "),
                                    QStringLiteral("nonsense"), QStringLiteral("")}) {
            QVERIFY2(!KRdp::usesRealInput(name), qPrintable(name));
        }
        QVERIFY(!KRdp::usesRealInput(QString()));
    }

    void lockOnDisconnectIsOnOrOffAndNothingElse()
    {
        QCOMPARE(KRdp::parseLockOnDisconnect(QStringLiteral("on")), std::optional<bool>(true));
        QCOMPARE(KRdp::parseLockOnDisconnect(QStringLiteral("off")), std::optional<bool>(false));
        for (const QString &bad : {QStringLiteral("maybe"), QStringLiteral("ON"), QStringLiteral("on "), QStringLiteral("true"), QStringLiteral(""), QString()}) {
            QVERIFY2(!KRdp::parseLockOnDisconnect(bad).has_value(), qPrintable(bad));
        }
    }

    void theSeatIsUserOrLoginWindow()
    {
        using KRdp::SeatMode;
        QCOMPARE(KRdp::parseSeat(QStringLiteral("user")), std::optional<SeatMode>(SeatMode::User));
        QCOMPARE(KRdp::parseSeat(QStringLiteral("login-window")), std::optional<SeatMode>(SeatMode::LoginWindow));
        QVERIFY(!KRdp::parseSeat(QStringLiteral("loginwindow")));
        QVERIFY(!KRdp::parseSeat(QStringLiteral("User")));
        QVERIFY(!KRdp::parseSeat(QString()));
    }

    void nothingIsLockedAtTheLoginWindow()
    {
        using KRdp::SeatMode;
        QVERIFY(KRdp::lockAllowed(SeatMode::User, true));
        QVERIFY(!KRdp::lockAllowed(SeatMode::User, false));
        QVERIFY(!KRdp::lockAllowed(SeatMode::LoginWindow, true)); // whatever --lock-on-disconnect says
        QVERIFY(!KRdp::lockAllowed(SeatMode::LoginWindow, false));
    }

    void aWorkerRetriesOnlyAfterABrokerRefusal_data()
    {
        using KRdp::FinishReason;
        QTest::addColumn<int>("reason");
        QTest::addColumn<bool>("retry");
        // Every finish reason that exists: the table must grow with the enum.
        QTest::newRow("asked to stop (signal)") << int(FinishReason::Requested) << false;
        QTest::newRow("the broker said stop") << int(FinishReason::BrokerStopped) << false;
        QTest::newRow("the broker refused before saying anything") << int(FinishReason::BrokerRefused) << true;
        QTest::newRow("the broker went after it had spoken") << int(FinishReason::BrokerLost) << false;
        QTest::newRow("an invalid record") << int(FinishReason::InvalidRecord) << false;
        QTest::newRow("a permission is missing") << int(FinishReason::PermissionMissing) << false;
        QTest::newRow("capture failed for good") << int(FinishReason::CaptureFatal) << false;
        QTest::newRow("the encoder failed") << int(FinishReason::EncoderFailed) << false;
        QTest::newRow("the console gate or watch ended it") << int(FinishReason::ConsoleGate) << false;
        QTest::newRow("no display at capture: the worker waits") << int(FinishReason::NoDisplays) << true;
        QTest::newRow("the login window is not confirmed: the worker waits") << int(FinishReason::ConsoleUnconfirmed) << true;
        QTest::newRow("the watch saw no login window and no user") << int(FinishReason::ConsoleUnreadable) << false;
    }
    void aWorkerRetriesOnlyAfterABrokerRefusal()
    {
        QFETCH(int, reason);
        QFETCH(bool, retry);
        QCOMPARE(KRdp::retryAfterFinish(KRdp::FinishReason(reason)), retry);
    }
    void theTableCoversEveryFinishReason()
    {
        QCOMPARE(int(KRdp::FinishReason::LastReason) + 1, 12); // the twelve rows of the table above: a new reason needs a row
    }

    // B7: which exit code for which end. The LoginWindow plist restarts only after a non-zero exit, so there 0 means "do not come back".
    void everyEndHasItsExitCodeAtTheLoginWindow_data()
    {
        using KRdp::FinishReason;
        QTest::addColumn<int>("reason");
        QTest::addColumn<int>("code"); // -1: no exit, the process retries
        QTest::newRow("SIGTERM at sign-in") << int(FinishReason::Requested) << 0;
        QTest::newRow("a user owns the console") << int(FinishReason::ConsoleGate) << 0;
        QTest::newRow("the broker said stop") << int(FinishReason::BrokerStopped) << 1;
        QTest::newRow("the broker refused") << int(FinishReason::BrokerRefused) << -1;
        QTest::newRow("the broker went away") << int(FinishReason::BrokerLost) << 1;
        QTest::newRow("an invalid record") << int(FinishReason::InvalidRecord) << 1;
        QTest::newRow("a permission is missing") << int(FinishReason::PermissionMissing) << 1;
        QTest::newRow("capture failed") << int(FinishReason::CaptureFatal) << 1;
        QTest::newRow("the encoder failed") << int(FinishReason::EncoderFailed) << 1;
        QTest::newRow("no display") << int(FinishReason::NoDisplays) << -1;
        QTest::newRow("the login window is not confirmed") << int(FinishReason::ConsoleUnconfirmed) << -1;
        QTest::newRow("unreadable twice, no user confirmed") << int(FinishReason::ConsoleUnreadable) << 1;
    }
    void everyEndHasItsExitCodeAtTheLoginWindow()
    {
        QFETCH(int, reason);
        QFETCH(int, code);
        const auto got = KRdp::workerExitCode(KRdp::SeatMode::LoginWindow, KRdp::FinishReason(reason));
        QCOMPARE(got.has_value() ? *got : -1, code);
        // Only a user on the console, or SIGTERM, may be the exit launchd does not undo.
        if (got && *got == 0) {
            QVERIFY(KRdp::FinishReason(reason) == KRdp::FinishReason::Requested || KRdp::FinishReason(reason) == KRdp::FinishReason::ConsoleGate);
        }
    }

    void theUserWorkerKeepsItsExitCodes_data()
    {
        using KRdp::FinishReason;
        QTest::addColumn<int>("reason");
        QTest::addColumn<int>("code");
        QTest::newRow("requested") << int(FinishReason::Requested) << 0;
        QTest::newRow("the broker said stop") << int(FinishReason::BrokerStopped) << 0;
        QTest::newRow("the broker went away") << int(FinishReason::BrokerLost) << 1;
        QTest::newRow("invalid record") << int(FinishReason::InvalidRecord) << 1;
        QTest::newRow("permission") << int(FinishReason::PermissionMissing) << 1;
        QTest::newRow("capture") << int(FinishReason::CaptureFatal) << 1;
        QTest::newRow("encoder") << int(FinishReason::EncoderFailed) << 1;
        QTest::newRow("refused") << int(FinishReason::BrokerRefused) << -1;
        QTest::newRow("no display") << int(FinishReason::NoDisplays) << -1;
    }
    void theUserWorkerKeepsItsExitCodes()
    {
        QFETCH(int, reason);
        QFETCH(int, code);
        const auto got = KRdp::workerExitCode(KRdp::SeatMode::User, KRdp::FinishReason(reason));
        QCOMPARE(got.has_value() ? *got : -1, code);
    }

    void theLoginWindowWatchIsOneHundredMilliseconds()
    {
        QCOMPARE(KRdp::LoginWindowWatchMs, 100);
    }

    void theRetryBackOffIsOneTwoThenFiveSeconds()
    {
        QCOMPARE(KRdp::refusalBackOffMs(1), 1000);
        QCOMPARE(KRdp::refusalBackOffMs(2), 2000);
        QCOMPARE(KRdp::refusalBackOffMs(3), 5000);
        QCOMPARE(KRdp::refusalBackOffMs(50), 5000);
        QCOMPARE(KRdp::refusalBackOffMs(0), 1000);
    }

    void theRefusalWaitGrowsOneTwoFiveAndHoldsTheNextTry()
    {
        KRdp::RefusalBackoff backoff;
        QVERIFY(backoff.mayTry(0)); // nothing refused yet
        backoff.refused(1000);
        QCOMPARE(backoff.refusals(), 1);
        QVERIFY(!backoff.mayTry(1999));
        QVERIFY(backoff.mayTry(2000)); // 1 s
        backoff.refused(2000);
        QVERIFY(!backoff.mayTry(3999));
        QVERIFY(backoff.mayTry(4000)); // 2 s
        backoff.refused(4000);
        QVERIFY(!backoff.mayTry(8999));
        QVERIFY(backoff.mayTry(9000)); // 5 s
        backoff.refused(9000);
        QVERIFY(!backoff.mayTry(13999));
        QVERIFY(backoff.mayTry(14000)); // 5 s steady
        QCOMPARE(backoff.refusals(), 4);
    }

    void theRefusalWaitStartsOverWhenTheBrokerAcceptsAWorker()
    {
        KRdp::RefusalBackoff backoff;
        backoff.observe(1, 501);
        for (int i = 0; i < 4; ++i) backoff.refused(0);
        backoff.accepted();
        QCOMPARE(backoff.refusals(), 0);
        QVERIFY(backoff.mayTry(0));
        backoff.refused(0);
        QVERIFY(backoff.mayTry(1000)); // 1 s again, not 5 s
    }

    void theRefusalWaitStartsOverWhenTheLoginWindowGateResultChanges()
    {
        KRdp::RefusalBackoff backoff;
        backoff.observe(1, 0);
        for (int i = 0; i < 4; ++i) backoff.refused(0);
        backoff.observe(1, 0); // the same: the wait stays
        QCOMPARE(backoff.refusals(), 4);
        backoff.observe(2, 0); // the gate result changed
        QCOMPARE(backoff.refusals(), 0);
        QVERIFY(backoff.mayTry(0));
    }

    void theRefusalWaitStartsOverWhenTheConsoleOwnerChanges()
    {
        KRdp::RefusalBackoff backoff;
        backoff.observe(0, 501);
        for (int i = 0; i < 4; ++i) backoff.refused(0);
        backoff.observe(0, 501);
        QCOMPARE(backoff.refusals(), 4);
        backoff.observe(0, 502);
        QCOMPARE(backoff.refusals(), 0);
        QVERIFY(backoff.mayTry(0));
    }

    void theFirstObservationNeverClearsAnything()
    {
        KRdp::RefusalBackoff backoff;
        backoff.refused(0);
        backoff.observe(0, 501);
        QCOMPARE(backoff.refusals(), 1);
    }

    void anotherUserOwningTheConsoleIsDetectedOnlyForANamedOtherUser_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("expected");
        QTest::newRow("me") << QStringLiteral("westers") << 501u << false;
        QTest::newRow("someone else") << QStringLiteral("anna") << 502u << true;
        QTest::newRow("login window") << QStringLiteral("loginwindow") << 0u << false;
        QTest::newRow("nobody") << QString() << 0u << false;
        QTest::newRow("root named") << QStringLiteral("root") << 0u << false;
    }
    void anotherUserOwningTheConsoleIsDetectedOnlyForANamedOtherUser()
    {
        QFETCH(QString, name);
        QFETCH(uint, uid);
        QFETCH(bool, expected);
        QCOMPARE(KRdp::anotherUserOwnsTheConsole(name, uid, 501), expected);
    }

    void aSecondUsersWorkerStaysQuietAndLogsOnce()
    {
        KRdp::OtherUserQuiet quiet;
        int proceeded = 0, logged = 0;
        for (int tick = 0; tick < 1000; ++tick) {
            switch (quiet.tick(QStringLiteral("anna"), 502, 501)) {
            case KRdp::OtherUserQuiet::Verdict::Proceed: ++proceeded; break; // a worker would be created, it could wake or lock
            case KRdp::OtherUserQuiet::Verdict::QuietFirst: ++logged; break;
            case KRdp::OtherUserQuiet::Verdict::Quiet: break;
            }
        }
        QCOMPARE(proceeded, 0);
        QCOMPARE(logged, 1);
        // The console comes back to this user: proceed. When the other user returns later, the line is written again, once.
        QCOMPARE(quiet.tick(QStringLiteral("westers"), 501, 501), KRdp::OtherUserQuiet::Verdict::Proceed);
        QCOMPARE(quiet.tick(QStringLiteral("anna"), 502, 501), KRdp::OtherUserQuiet::Verdict::QuietFirst);
        QCOMPARE(quiet.tick(QStringLiteral("anna"), 502, 501), KRdp::OtherUserQuiet::Verdict::Quiet);
    }

    void onlyCaptureWakesAndLocksThisMac()
    {
        QVERIFY(KRdp::guardsRealScreen(QStringLiteral("capture")));
        for (const QString &name : {QStringLiteral("testpattern"), QStringLiteral("fake"), QStringLiteral("Capture"), QStringLiteral(""), QString()}) {
            QVERIFY2(!KRdp::guardsRealScreen(name), qPrintable(name));
        }
    }
};

QTEST_GUILESS_MAIN(MacInputSourceChoiceTest)
#include "MacInputSourceChoiceTest.moc"
