// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QDebug>
#include <QTest>

#include "MacSystem.h"

using namespace KRdp;

class MacSystemTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // Reads only. wake(), holdAwake() and requestLock() are never called here: they change the Mac's display, power and lock,
    // which only Steve's live steps do. What the answers are depends on the Mac and on the session this runs in (an ssh session
    // has no window server), so the test pins that reading twice agrees and nothing crashes.
    void readingTheDisplayAndTheSessionIsStable()
    {
        const auto power = makeMacDisplayPower();
        const auto session = makeMacScreenSession();
        QVERIFY(power);
        QVERIFY(session);
        const std::optional<bool> asleep = power->displayAsleep();
        const std::optional<bool> locked = session->isLocked();
        const QByteArray identity = session->identity();
        QCOMPARE(session->isLocked().has_value(), locked.has_value());
        QCOMPARE(session->isLocked().value_or(false), locked.value_or(false));
        QCOMPARE(session->identity(), identity);
        QCOMPARE(power->displayAsleep().value_or(false), asleep.value_or(false));
        qInfo() << "asleep" << (asleep ? int(*asleep) : -1) << "locked" << (locked ? int(*locked) : -1) << "identity bytes" << identity.size();
    }

    // A no-crash smoke test: nothing is held, so there is nothing to compare; it only pins that releasing twice is harmless.
    void releasingWhenNothingIsHeldIsHarmless()
    {
        const auto power = makeMacDisplayPower();
        power->releaseAwake();
        power->releaseAwake();
    }
};

QTEST_GUILESS_MAIN(MacSystemTest)
#include "MacSystemTest.moc"
