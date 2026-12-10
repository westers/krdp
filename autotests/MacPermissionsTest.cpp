// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "Permissions.h"

using namespace KRdp;

class MacPermissionsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void nothingIsMissingWhenEverythingIsAllowed()
    {
        const PermissionState state{true, true};
        QVERIFY(state.all());
        QVERIFY(state.missingTokens().isEmpty());
        QVERIFY(state.missingNames().isEmpty());
    }

    void missingPermissionsAreNamedForTheWireAndForThePerson()
    {
        QCOMPARE(PermissionState({false, true}).missingTokens(), QByteArray("screen-recording"));
        QCOMPARE(PermissionState({true, false}).missingTokens(), QByteArray("accessibility"));
        QCOMPARE(PermissionState({false, false}).missingTokens(), QByteArray("screen-recording,accessibility"));
        QCOMPARE(PermissionState({false, false}).missingNames(),
                 QStringList({QStringLiteral("Screen & System Audio Recording"), QStringLiteral("Accessibility")}));
        QVERIFY(!PermissionState({false, true}).all());
    }

    // MANUAL / GATE CHECK, skipped by default: it calls the real CGPreflight*/AXIsProcessTrusted. Run it on a Mac with
    // FARSIDE_TEST_REAL_PERMISSIONS=1 (check() must never prompt; the answer depends on the machine, so only the shape is asserted).
    void theSystemCheckReturnsWithoutAsking()
    {
        if (qEnvironmentVariableIntValue("FARSIDE_TEST_REAL_PERMISSIONS") != 1)
            QSKIP("manual check: set FARSIDE_TEST_REAL_PERMISSIONS=1 to call the real permission APIs");
        const auto permissions = Permissions::system();
        QVERIFY(permissions);
        const PermissionState state = permissions->check();
        QCOMPARE(state.all(), state.screenRecording && state.accessibility);
        QCOMPARE(state.missingTokens().isEmpty(), state.all());
        QCOMPARE(state.firstMissing().has_value(), !state.all());
    }

    // The grant run asks for one permission per run, Screen Recording first (D5): macOS applies it to a new process only.
    void theGrantRunAsksForTheFirstMissingPermissionOnly()
    {
        QVERIFY(PermissionState({false, false}).firstMissing() == PermissionKind::ScreenRecording);
        QVERIFY(PermissionState({false, true}).firstMissing() == PermissionKind::ScreenRecording);
        QVERIFY(PermissionState({true, false}).firstMissing() == PermissionKind::Accessibility);
        QVERIFY(!PermissionState({true, true}).firstMissing());
        QCOMPARE(permissionName(PermissionKind::ScreenRecording), QStringLiteral("Screen & System Audio Recording"));
        QCOMPARE(permissionName(PermissionKind::Accessibility), QStringLiteral("Accessibility"));
    }
};

QTEST_GUILESS_MAIN(MacPermissionsTest)
#include "MacPermissionsTest.moc"
