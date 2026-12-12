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
    void theLoginWindowIsNobody()
    {
        QVERIFY(MacConsoleSeat::sessionsFor({}, 0).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("loginwindow"), 88).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("root"), 0).isEmpty());
    }

    // lwprobe: removed in plan B. The test route's root seat exists only with the switch.
    void theRootSeatNeedsTheSwitch()
    {
        // Today's three refusals, with the switch off (explicitly, and by the default of this test process).
        QVERIFY(MacConsoleSeat::sessionsFor({}, 0, false).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("loginwindow"), 0, false).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("root"), 0, false).isEmpty());
        QVERIFY(MacConsoleSeat::sessionsFor({}, 0).isEmpty());
        QVERIFY(!ConsoleHandoff::targetFor(MacConsoleSeat::sessionsFor({}, 0)).valid());
        // With the switch: a root seat when nobody owns the console, and only then.
        for (const QString &name : {QString(), QStringLiteral("loginwindow")}) {
            const auto sessions = MacConsoleSeat::sessionsFor(name, 0, true);
            QCOMPARE(sessions.size(), 1);
            QCOMPARE(sessions.first().uid, 0u);
            QCOMPARE(sessions.first().id, QStringLiteral("console-0"));
            QVERIFY(ConsoleSeat::isPhysicalUser(sessions.first()));
            QVERIFY(ConsoleSeat::activeSessionUid(sessions, ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("seat0"), true).has_value());
            QVERIFY((ConsoleHandoff::Target{ConsoleSeat::Adapter::PhysicalUser, sessions.first().id, 0}.valid(true)));
        }
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("root"), 0, true).isEmpty()); // a named root user is still nobody's desktop
        QVERIFY(MacConsoleSeat::sessionsFor({}, 88, true).isEmpty()); // an empty name with a user uid: still refused
        QVERIFY(MacConsoleSeat::sessionsFor(QStringLiteral("loginwindow"), 88, true).isEmpty());
        // A signed-in user is the same with or without the switch.
        QCOMPARE(MacConsoleSeat::sessionsFor(QStringLiteral("steve"), 501, true), MacConsoleSeat::sessionsFor(QStringLiteral("steve"), 501, false));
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
