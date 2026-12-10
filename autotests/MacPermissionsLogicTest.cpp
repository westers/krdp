// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "Permissions.h"

using namespace KRdp;

class MacPermissionsLogicTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void exitZeroIsTrusted() { QCOMPARE(accessibilityFromProbe({true, false, false, 0}), std::optional<bool>(true)); }
    void exitOneIsNotTrusted() { QCOMPARE(accessibilityFromProbe({true, false, false, 1}), std::optional<bool>(false)); }
    void anyNonZeroExitIsNotTrusted() { QCOMPARE(accessibilityFromProbe({true, false, false, 2}), std::optional<bool>(false)); }
    void failureToStartCannotTell() { QVERIFY(!accessibilityFromProbe({false, false, false, -1}).has_value()); }
    void timeoutCannotTell()
    {
        QVERIFY(!accessibilityFromProbe({true, true, false, -1}).has_value());
        QVERIFY(!accessibilityFromProbe({false, true, false, -1}).has_value());
    }
    void crashCannotTell() { QVERIFY(!accessibilityFromProbe({true, false, true, 11}).has_value()); }
    void theArgumentIsRecognised()
    {
        char program[] = "farside-worker";
        char other[] = "--source";
        char value[] = "capture";
        char probe[] = "--probe-accessibility";
        char *with[] = {program, other, value, probe};
        char *without[] = {program, other, value};
        char *prefix[] = {program, const_cast<char *>("--probe-accessibility-x")};
        QVERIFY(wantsAccessibilityProbe(4, with));
        QVERIFY(!wantsAccessibilityProbe(3, without));
        QVERIFY(!wantsAccessibilityProbe(1, without));
        QVERIFY(!wantsAccessibilityProbe(2, prefix));
        QCOMPARE(QByteArray(ProbeAccessibilityArgument), QByteArray("--probe-accessibility"));
    }
};

QTEST_GUILESS_MAIN(MacPermissionsLogicTest)
#include "MacPermissionsLogicTest.moc"
