// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSignalSpy>
#include <QTest>

#include "ConsoleHandoff.h"
#include "MacConsoleSeat.h"

using namespace KRdp;

class MacConsoleSeatTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theLoginWindowIsTheSeatWhenNobodyOwnsTheConsole()
    {
        for (const QString &name : {QString(), QStringLiteral("loginwindow")}) {
            const auto sessions = MacConsoleSeat::sessionsFor(name, 0);
            QCOMPARE(sessions.size(), 1);
            QVERIFY(sessions.first().loginWindow);
            QCOMPARE(sessions.first().uid, 0u);
            QCOMPARE(sessions.first().id, QStringLiteral("console-loginwindow"));
            const auto target = ConsoleHandoff::targetFor(sessions);
            QVERIFY(target.valid());
            QCOMPARE(target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        }
    }

    void everythingElseThatLooksLikeNobodyIsRefused()
    {
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("root"), 0).isEmpty()); // a named root user is nobody's desktop
        QVERIFY(MacConsoleSeat::sessionsFor({}, 88).isEmpty());                    // no name but a user id: unclear, refused
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("loginwindow"), 88).isEmpty());
    }

    void aSignedInUserIsTheTarget()
    {
        const auto sessions = MacConsoleSeat::sessionsFor(QStringLiteral("steve"), 501);
        QCOMPARE(sessions.size(), 1);
        const auto target = ConsoleHandoff::targetFor(sessions);
        QVERIFY(target.valid());
        QCOMPARE(target.adapter, ConsoleSeat::Adapter::PhysicalUser);
        QCOMPARE(target.uid, 501u);
        QCOMPARE(target.sessionId, QStringLiteral("console-501"));
        QVERIFY(!sessions.first().loginWindow);
        QCOMPARE(target.kind, ConsoleHandoff::Target::Kind::User);
    }

    void onlyChangesArePublished()
    {
        MacConsoleSeat::Watcher::ConsoleUser now{QStringLiteral("steve"), 501};
        MacConsoleSeat::Watcher watcher([&now] { return now; });
        QSignalSpy spy(&watcher, &MacConsoleSeat::Watcher::sessionsChanged);
        watcher.poll();
        watcher.poll();
        QCOMPARE(spy.size(), 1);
        now = {};
        watcher.poll();
        QCOMPARE(spy.size(), 2);
    }
};

QTEST_GUILESS_MAIN(MacConsoleSeatTest)
#include "MacConsoleSeatTest.moc"
