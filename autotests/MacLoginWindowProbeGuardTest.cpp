// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "LoginWindowProbeGuard.h"
#include "LoginWindowProbeKeys.h"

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

    void twoSignalsMustAgree_data()
    {
        QTest::addColumn<QString>("user");
        QTest::addColumn<uint>("uid");
        QTest::addColumn<bool>("statOk");
        QTest::addColumn<uint>("owner");
        QTest::addColumn<bool>("expected");
        QTest::newRow("empty, root, device root") << QString() << 0u << true << 0u << true;
        QTest::newRow("loginwindow, root, device root") << QStringLiteral("loginwindow") << 0u << true << 0u << true;
        QTest::newRow("failed lookup but a user owns the device") << QString() << 0u << true << 501u << false;
        QTest::newRow("stat failed") << QString() << 0u << false << 0u << false;
        QTest::newRow("signed in, device user") << QStringLiteral("westers") << 501u << true << 501u << false;
        QTest::newRow("loginwindow but a user owns the device") << QStringLiteral("loginwindow") << 0u << true << 501u << false;
    }
    void twoSignalsMustAgree()
    {
        QFETCH(QString, user);
        QFETCH(uint, uid);
        QFETCH(bool, statOk);
        QFETCH(uint, owner);
        QFETCH(bool, expected);
        QCOMPARE(mayPostAtLoginWindow(user, uid, statOk, owner), expected);
    }
    void variantNamesAreExactlyTheFourCurrentOnes()
    {
        int count = 0;
        const char *const *variants = loginWindowTypeVariants(&count);
        QStringList names;
        for (int i = 0; i < count; ++i) names << QLatin1String(variants[i]);
        QCOMPARE(names, (QStringList{QStringLiteral("iohid-console-uid"), QStringLiteral("iohid"), QStringLiteral("iohid-abs"), QStringLiteral("null")}));
        for (const QString &name : names) QVERIFY(isLoginWindowTypeVariant(name));
        for (const char *dropped : {"hid", "private", "session", "combined", "pid", "vhid", "", "NULL", "iohid ", "iohid-rel", "iohid-console", "type"}) QVERIFY2(!isLoginWindowTypeVariant(QLatin1String(dropped)), dropped);
    }
    void consoleSessionPicksTheOnConsoleEntry()
    {
        QVERIFY(!selectConsoleSession({}).has_value());
        QVERIFY(!selectConsoleSession({{false, 501, 20, true}}).has_value());
        const auto only = selectConsoleSession({{true, 88, 88, false}});
        QVERIFY(only.has_value());
        QCOMPARE(only->uid, 88u);
        QCOMPARE(only->gid, 88u);
        QVERIFY(!only->loginDone);
        const auto second = selectConsoleSession({{false, 501, 20, true}, {true, 0, 0, true}});
        QVERIFY(second.has_value());
        QCOMPARE(second->uid, 0u);
        QVERIFY(second->loginDone);
    }
};

QTEST_GUILESS_MAIN(MacLoginWindowProbeGuardTest)
#include "MacLoginWindowProbeGuardTest.moc"
