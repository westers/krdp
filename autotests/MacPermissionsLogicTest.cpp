// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "Permissions.h"

using namespace KRdp;

class MacPermissionsLogicTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void apiDisabledIsNotTrusted() { QVERIFY(!accessibilityFromAxError(-25211)); QCOMPARE(AxErrorApiDisabled, -25211); }
    void successIsTrusted() { QVERIFY(accessibilityFromAxError(0)); }
    void noValueIsTrusted() { QVERIFY(accessibilityFromAxError(-25212)); }
    void otherErrorsAreTrusted() { QVERIFY(accessibilityFromAxError(-25205)); QVERIFY(accessibilityFromAxError(-25204)); }
};

QTEST_GUILESS_MAIN(MacPermissionsLogicTest)
#include "MacPermissionsLogicTest.moc"
