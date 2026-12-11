// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "LoginWindowProbeGuard.h"

using namespace KRdp;

class MacLoginWindowProbeGuardTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void onlyAnUnownedConsoleIsTheLoginWindow_data()
    {
        QTest::addColumn<QString>("user");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("expected");
        QTest::newRow("empty name, root") << QString() << 0u << true;
        QTest::newRow("loginwindow, root") << QStringLiteral("loginwindow") << 0u << true;
        QTest::newRow("signed-in user") << QStringLiteral("westers") << 501u << false;
        QTest::newRow("empty name, user uid") << QString() << 501u << false;
        QTest::newRow("user name, root uid") << QStringLiteral("westers") << 0u << false;
        QTest::newRow("root as name") << QStringLiteral("root") << 0u << false;
    }
    void onlyAnUnownedConsoleIsTheLoginWindow()
    {
        QFETCH(QString, user);
        QFETCH(uint, uid);
        QFETCH(bool, expected);
        QCOMPARE(consoleIsLoginWindow(user, uid), expected);
    }
};

QTEST_GUILESS_MAIN(MacLoginWindowProbeGuardTest)
#include "MacLoginWindowProbeGuardTest.moc"
