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
    void variantNamesAreExactlyTheFiveCurrentOnes()
    {
        int count = 0;
        const char *const *variants = loginWindowTypeVariants(&count);
        QStringList names;
        for (int i = 0; i < count; ++i) names << QLatin1String(variants[i]);
        QCOMPARE(names, (QStringList{QStringLiteral("null"), QStringLiteral("combined"), QStringLiteral("pid"), QStringLiteral("iohid"), QStringLiteral("vhid")}));
        for (const QString &name : names) QVERIFY(isLoginWindowTypeVariant(name));
        for (const char *dropped : {"hid", "private", "session", "", "NULL", "vhid ", "type"}) QVERIFY2(!isLoginWindowTypeVariant(QLatin1String(dropped)), dropped);
    }

    void aBootReportIsEightBytesWithTheKeyInByteTwo_data()
    {
        QTest::addColumn<quint8>("usage");
        QTest::newRow("f") << UsbUsage::F;
        QTest::newRow("s") << UsbUsage::S;
        QTest::newRow("d") << UsbUsage::D;
        QTest::newRow("delete") << UsbUsage::Delete;
    }
    void aBootReportIsEightBytesWithTheKeyInByteTwo()
    {
        QFETCH(quint8, usage);
        const QByteArray report = bootKeyboardReport(usage);
        QCOMPARE(report.size(), 8);
        QCOMPARE(quint8(report[0]), quint8(0)); // no modifier, ever
        QCOMPARE(quint8(report[1]), quint8(0));
        QCOMPARE(quint8(report[2]), usage);
        for (int i = 3; i < 8; ++i) QCOMPARE(quint8(report[i]), quint8(0));
    }

    void theReleaseReportIsAllZero()
    {
        QCOMPARE(bootKeyboardReleaseReport(), QByteArray(8, '\0'));
    }

    void theUsagesAreTheLettersAndDeleteOnly()
    {
        QCOMPARE(UsbUsage::F, quint8(0x09));
        QCOMPARE(UsbUsage::S, quint8(0x16));
        QCOMPARE(UsbUsage::D, quint8(0x07));
        QCOMPARE(UsbUsage::Delete, quint8(0x2A));
        // Never Enter (0x28), Escape (0x29), Tab (0x2B), Return (0x58 keypad Enter) or a modifier (0xE0..0xE7).
        for (quint8 usage : {UsbUsage::F, UsbUsage::S, UsbUsage::D, UsbUsage::Delete}) {
            QVERIFY(usage != 0x28 && usage != 0x29 && usage != 0x2B && usage != 0x58);
            QVERIFY(usage < 0xE0);
        }
    }

    void theDescriptorIsAWellFormedBootKeyboard()
    {
        const QByteArray descriptor = bootKeyboardReportDescriptor();
        QVERIFY(descriptor.startsWith(QByteArray::fromHex("05010906A101")));
        QVERIFY(descriptor.endsWith(QByteArray::fromHex("C0")));
        QCOMPARE(descriptor.count(char(0xA1)), 1); // one collection ...
        QCOMPARE(descriptor.count(char(0xC0)), 1); // ... one end
        QVERIFY(descriptor.contains(QByteArray::fromHex("750195088102950175088101"))); // 8 modifier bits, then the reserved byte
    }
    void aMouseReportIsThreeBytesWithNoButton()
    {
        QCOMPARE(mouseReport(5, 5), QByteArray::fromHex("000505"));
        QCOMPARE(mouseReport(-5, -5), QByteArray::fromHex("00fbfb"));
        QCOMPARE(mouseReport(0, 0), QByteArray(3, '\0'));
        for (int d = -127; d <= 127; ++d) QCOMPARE(quint8(mouseReport(qint8(d), qint8(-d))[0]), quint8(0)); // buttons: never
    }

    void theMouseDescriptorIsAWellFormedRelativeMouse()
    {
        const QByteArray descriptor = mouseReportDescriptor();
        QVERIFY(descriptor.startsWith(QByteArray::fromHex("05010902A101")));
        QVERIFY(descriptor.endsWith(QByteArray::fromHex("C0C0")));
        QVERIFY(descriptor.contains(QByteArray::fromHex("093009311581257F750895028106")));
    }
};

QTEST_GUILESS_MAIN(MacLoginWindowProbeGuardTest)
#include "MacLoginWindowProbeGuardTest.moc"
