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
