// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "CaptureErrorClass.h"

using namespace KRdp;
using Kind = CaptureErrorClass::Kind;

class MacCaptureErrorClassTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void userDeclinedIsPermissionDenied()
    {
        for (const bool preflight : {false, true}) {
            const auto result = classifyCaptureError(QString::fromLatin1(kScStreamErrorDomain), -3801, preflight);
            QCOMPARE(result.kind, Kind::PermissionDenied);
            QCOMPARE(QString::fromLatin1(result.branch), QStringLiteral("user-declined"));
        }
    }
    void unrelatedStreamCodeIsTransientWhateverPreflightSays()
    {
        for (const bool preflight : {false, true}) {
            for (const int code : {-3802, -3805, -3811, 0, 42}) {
                QCOMPARE(classifyCaptureError(QString::fromLatin1(kScStreamErrorDomain), code, preflight).kind, Kind::Transient);
            }
        }
    }
    void declinedCodeInAnotherDomainIsTransient()
    {
        QCOMPARE(classifyCaptureError(QStringLiteral("NSCocoaErrorDomain"), -3801, false).kind, Kind::Transient);
        QCOMPARE(classifyCaptureError(QString(), -3801, true).kind, Kind::Transient);
    }
};

QTEST_GUILESS_MAIN(MacCaptureErrorClassTest)
#include "MacCaptureErrorClassTest.moc"
