// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "SessionLockState.h"

using namespace KRdp;

class MacSessionLockStateTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // An unreadable dictionary is "unknown", never "locked": the guard must then request a lock instead of believing one exists.
    void anUnreadableDictionaryIsUnknown()
    {
        QVERIFY(!lockStateFromSession(false, false, false).has_value());
        QVERIFY(!lockStateFromSession(false, true, true).has_value());
    }
    void aDictionaryWithoutTheKeyIsUnlocked()
    {
        QCOMPARE(lockStateFromSession(true, false, false), std::optional<bool>(false));
        QCOMPARE(lockStateFromSession(true, false, true), std::optional<bool>(false));
    }
    void theKeyDecidesWhenPresent()
    {
        QCOMPARE(lockStateFromSession(true, true, true), std::optional<bool>(true));
        QCOMPARE(lockStateFromSession(true, true, false), std::optional<bool>(false));
    }
};

QTEST_GUILESS_MAIN(MacSessionLockStateTest)
#include "MacSessionLockStateTest.moc"
