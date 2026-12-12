// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B.
// The guarded places were replaced by the login-window seat kind (plan B task 1); what is left tests the route switch and the account names.
#include <QTest>

#include "LwprobeRoute.h"

using namespace KRdp;

class LwprobeRouteTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theSwitchIsExactlyOne()
    {
        QVERIFY(LwprobeRoute::switchedOn("1"));
        QVERIFY(!LwprobeRoute::switchedOn(""));
        QVERIFY(!LwprobeRoute::switchedOn("0"));
        QVERIFY(!LwprobeRoute::switchedOn("true"));
        QVERIFY(!LwprobeRoute::switchedOn("11"));
        QVERIFY(!LwprobeRoute::switchedOn(" 1"));
    }

    void theTestProcessHasNoSwitch()
    {
        // The default of every guarded place reads the environment of this process: it must be off here (and always off off macOS).
        QVERIFY(!LwprobeRoute::enabled());
        QVERIFY(!LwprobeRoute::admittedUid().has_value());
    }

    void accountNames_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("valid");
        QTest::newRow("plain") << QStringLiteral("westers") << true;
        QTest::newRow("underscore start") << QStringLiteral("_www") << true;
        QTest::newRow("digits and dash") << QStringLiteral("a1-b_2") << true;
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("digit first") << QStringLiteral("1abc") << false;
        QTest::newRow("dash first") << QStringLiteral("-abc") << false;
        QTest::newRow("upper case") << QStringLiteral("Steve") << false;
        QTest::newRow("space") << QStringLiteral("a b") << false;
        QTest::newRow("quote") << QStringLiteral("a\"b") << false;
        QTest::newRow("markup") << QStringLiteral("a<b>") << false;
        QTest::newRow("slash") << QStringLiteral("a/b") << false;
        QTest::newRow("newline") << QStringLiteral("a\nb") << false;
        QTest::newRow("32 characters") << QString(32, QLatin1Char('a')) << false;
        QTest::newRow("31 characters") << QString(31, QLatin1Char('a')) << true;
    }
    void accountNames()
    {
        QFETCH(QString, name);
        QFETCH(bool, valid);
        QCOMPARE(LwprobeRoute::validAccountName(name), valid);
    }

    void theAdmittedUidNeedsTheSwitchAndAValidNonRootAccount()
    {
        const auto lookup = [](const QString &name) -> std::optional<quint32> {
            if (name == QLatin1String("westers")) return 501u;
            if (name == QLatin1String("daemon")) return 0u;
            return std::nullopt;
        };
        QCOMPARE(LwprobeRoute::admittedUid(true, QStringLiteral("westers"), lookup), std::optional<quint32>(501));
        QVERIFY(!LwprobeRoute::admittedUid(false, QStringLiteral("westers"), lookup)); // switch off
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("nobody-here"), lookup)); // unknown account
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("daemon"), lookup)); // never uid 0
        QVERIFY(!LwprobeRoute::admittedUid(true, QString(), lookup)); // no name
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("Westers"), lookup)); // not a valid name
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("westers"), {})); // no lookup
    }
};

QTEST_GUILESS_MAIN(LwprobeRouteTest)
#include "LwprobeRouteTest.moc"
