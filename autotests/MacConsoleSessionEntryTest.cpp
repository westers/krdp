// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "ConsoleSessionEntry.h"

using namespace KRdp;

class MacConsoleSessionEntryTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void consoleSessionPicksTheOnConsoleEntry()
    {
        QVERIFY(!selectConsoleSession({}).has_value());
        QVERIFY(!selectConsoleSession({{false, 501, 20, true}}).has_value());
        const auto only = selectConsoleSession({{true, 88, 88, false}});
        QVERIFY(only.has_value());
        QCOMPARE(*only->uid, qint64(88));
        QCOMPARE(*only->gid, qint64(88));
        QVERIFY(only->loginDone.has_value() && !*only->loginDone);
        const auto second = selectConsoleSession({{false, 501, 20, true}, {true, 0, 0, true}});
        QVERIFY(second.has_value());
        QCOMPARE(*second->uid, qint64(0));
        QVERIFY(second->loginDone.has_value() && *second->loginDone);
    }
    void consoleSessionFirstOnConsoleEntryWins()
    {
        const auto picked = selectConsoleSession({{true, 88, 88, false}, {true, 501, 20, true}});
        QVERIFY(picked.has_value());
        QCOMPARE(*picked->uid, qint64(88));
    }
    void consoleSessionIdsMustBePresentAndInRange()
    {
        const auto problem = [](const ConsoleSessionEntry &entry) { const char *p = consoleSessionIdProblem(entry); return p ? QString::fromLatin1(p) : QString(); };
        QCOMPARE(problem({true, 88, 88, false}), QString());
        QCOMPARE(problem({true, 0, 0, false}), QString());
        QCOMPARE(problem({true, 65535, 65535, false}), QString());
        QCOMPARE(problem({true, std::nullopt, 88, false}), QStringLiteral("kCGSSessionUserIDKey"));
        QCOMPARE(problem({true, 88, std::nullopt, false}), QStringLiteral("kCGSSessionGroupIDKey"));
        QCOMPARE(problem({true, -1, 88, false}), QStringLiteral("kCGSSessionUserIDKey"));
        QCOMPARE(problem({true, 88, -5, false}), QStringLiteral("kCGSSessionGroupIDKey"));
        QCOMPARE(problem({true, 65536, 88, false}), QStringLiteral("kCGSSessionUserIDKey"));
        QCOMPARE(problem({true, 88, qint64(4294967295LL), false}), QStringLiteral("kCGSSessionGroupIDKey"));
    }
};

QTEST_GUILESS_MAIN(MacConsoleSessionEntryTest)
#include "MacConsoleSessionEntryTest.moc"
