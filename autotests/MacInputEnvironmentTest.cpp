// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "MacInputEnvironment.h"

using namespace KRdp;

class MacInputEnvironmentTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // No session dictionary is an unknown state: it counts as locked. Without the key a present dictionary is unlocked.
    void anUnknownSessionCountsAsLocked()
    {
        QVERIFY(lockedFromSessionValue(false, false, false));
        QVERIFY(lockedFromSessionValue(false, true, false));
        QVERIFY(!lockedFromSessionValue(true, false, false));
        QVERIFY(!lockedFromSessionValue(true, true, false));
        QVERIFY(lockedFromSessionValue(true, true, true));
    }

    // At the login window a password is typed: the context says locked whatever this process sees, so the non-U.S. layout refusal and the
    // no-Unicode-text rule apply as on the lock screen.
    void passwordEntryReportsLockedWhatEverTheSession()
    {
        const auto environment = makeMacInputEnvironment(true);
        QVERIFY(environment);
        QVERIFY(environment->context().locked);
    }

    // The state is only read. What it is depends on the Mac and the session this runs in, so the test pins only that
    // reading twice in a row agrees and never crashes (an ssh session has no window server: the layout may be unknown).
    void readingTheStateIsStableAndNeverPrompts()
    {
        const auto environment = makeMacInputEnvironment();
        QVERIFY(environment);
        const InputContext first = environment->context();
        const InputContext second = environment->context();
        QCOMPARE(first.locked, second.locked);
        QCOMPARE(first.usLayout, second.usLayout);
        (void)environment->secureInputEnabled();
        qInfo() << "locked" << first.locked << "usLayout" << first.usLayout; // evidence for a person; no key or text
    }
};

QTEST_GUILESS_MAIN(MacInputEnvironmentTest)
#include "MacInputEnvironmentTest.moc"
