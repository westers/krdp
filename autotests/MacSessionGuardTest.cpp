// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSignalSpy>
#include <QTest>

#include "MacSessionFakes.h"
#include "NullSessionMarker.h"
#include "SessionGuard.h"

using namespace KRdp;
using namespace KRdpFakes;
using namespace Qt::StringLiterals;

namespace
{
QStringList s_messages;
void collectMessage(QtMsgType, const QMessageLogContext &, const QString &message)
{
    s_messages << message;
}

struct Rig {
    std::shared_ptr<FakePower> power = std::make_shared<FakePower>();
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>();
    std::shared_ptr<MarkerState> marker = std::make_shared<MarkerState>();
    std::unique_ptr<SessionGuard> guard;
    explicit Rig(SessionGuard::Options options = fast())
        : guard(std::make_unique<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), options))
    {
    }
};
}

class MacSessionGuardTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // ---- wake and hold -------------------------------------------------------------------------------------------------------

    void anActiveViewerWakesThenHoldsTheDisplay()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        QCOMPARE(rig.power->calls, (QStringList{u"wake"_s, u"hold"_s}));
        QVERIFY(rig.guard->holdingAwake());
        rig.guard->setViewerPolicy(true, true); // the same policy again changes nothing
        QCOMPARE(rig.power->calls.size(), 2);
    }

    void aViewerWithWakeDisabledIsNotWokenButIsStillASession()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, false);
        QVERIFY(rig.power->calls.isEmpty());
        QVERIFY(!rig.guard->holdingAwake());
        QVERIFY(rig.guard->sessionOpen());
        QVERIFY(rig.marker->content.has_value());
    }

    void turningWakeOffReleasesTheHold()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(true, false);
        QVERIFY(!rig.guard->holdingAwake());
        QCOMPARE(rig.power->calls.last(), u"release"_s);
    }

    void aRefusedHoldIsRetriedByTheNextPolicy()
    {
        Rig rig;
        rig.power->refuseHold = true;
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(!rig.guard->holdingAwake());
        rig.power->refuseHold = false;
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(rig.guard->holdingAwake());
    }

    void aSleepingDisplayIsWokenAgainWhileAViewerWatches()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        QCOMPARE(rig.power->calls.count(u"wake"_s), 1);
        rig.power->asleep = true;
        QTRY_VERIFY_WITH_TIMEOUT(rig.power->calls.count(u"wake"_s) >= 2, 2000);
        rig.power->asleep = false;
        const int wakes = rig.power->calls.count(u"wake"_s);
        QTest::qWait(150);
        QCOMPARE(rig.power->calls.count(u"wake"_s), wakes); // an awake display is left alone
    }

    void aPolicyRepeatedFasterThanTheRewakeDoesNotStarveIt()
    {
        Rig rig; // rewakeMs 40
        rig.guard->setViewerPolicy(true, true);
        rig.power->asleep = true;
        for (int i = 0; i < 20; ++i) { // the same policy every 10 ms for 200 ms
            QTest::qWait(10);
            rig.guard->setViewerPolicy(true, true);
        }
        QVERIFY(rig.power->calls.count(u"wake"_s) >= 2);
    }

    void noWakeCallsAfterTheViewerLeft()
    {
        Rig rig;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        rig.power->asleep = true;
        QTest::qWait(150);
        QCOMPARE(rig.power->calls.count(u"wake"_s), 1);
    }

    void destroyingTheGuardReleasesTheHold()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(rig.power->held);
        rig.guard.reset();
        QVERIFY(!rig.power->held);
    }

    // ---- lock after the last viewer ------------------------------------------------------------------------------------------

    void aGoneViewerLocksAfterTheDelayAndReleasesTheHold()
    {
        Rig rig;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QCOMPARE(rig.session->requests, 0); // not before the delay
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 1);
        QVERIFY(!rig.guard->holdingAwake());
        QCOMPARE(rig.power->calls.last(), u"release"_s);
        QVERIFY(!rig.marker->content.has_value());
        QVERIFY(!rig.guard->sessionOpen());
    }

    void aViewerBackBeforeTheDelayIsABlipNotALock()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTest::qWait(20);
        rig.guard->setViewerPolicy(true, true);
        QTest::qWait(200);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(rig.guard->holdingAwake());
        QVERIFY(rig.marker->content.has_value());
    }

    void aViewerBackWhileTheLockIsConfirmedKeepsItsSession()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000);
        rig.guard->setViewerPolicy(true, true); // back while the lock is being confirmed
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QVERIFY(rig.guard->sessionOpen());
        QVERIFY(rig.guard->holdingAwake());
        QVERIFY(rig.marker->content.has_value()); // the new viewer's marker was not wiped by the old lock
    }

    void anAlreadyLockedScreenIsNotLockedAgain()
    {
        Rig rig;
        rig.session->locked = true;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(!rig.marker->content.has_value());
    }

    void aRefusedRequestStillWaitsForTheLockToShow()
    {
        Rig rig;
        rig.session->accept = false; // the call said no, the screen locks anyway
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 1);
    }

    void aLockThatIsNeverConfirmedIsRetriedThenReported()
    {
        Rig rig;
        rig.session->neverLocks = true;
        QSignalSpy failed(rig.guard.get(), &SessionGuard::lockFailed);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 3000);
        QCOMPARE(rig.session->requests, 3); // the three attempts of the delayed lock
        QVERIFY(!rig.guard->holdingAwake()); // a failed lock does not keep the display held
    }

    void aFailedLockKeepsTheMarkerForTheNextStart()
    {
        Rig rig;
        rig.session->neverLocks = true;
        QSignalSpy failed(rig.guard.get(), &SessionGuard::lockFailed);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 3000);
        QVERIFY(rig.marker->content.has_value());
    }

    void lockingOffReleasesWithoutLocking()
    {
        SessionGuard::Options options = fast();
        options.lockOnDisconnect = false;
        Rig rig(options);
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QCOMPARE(rig.power->calls.last(), u"release"_s); // at once: no delay without a lock
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 0);
        QCOMPARE(locked.size(), 0);
        QVERIFY(!rig.marker->content.has_value());
        QVERIFY(!rig.guard->sessionOpen());
    }

    // The login-window worker: lock switched off by lockAllowed(), no marker file. A disconnect wakes and holds, then releases, and never locks.
    void theLoginWindowGuardNeverLocksAndKeepsNoMarker()
    {
        auto power = std::make_shared<FakePower>();
        auto session = std::make_shared<FakeSession>();
        SessionGuard::Options options = fast();
        options.lockOnDisconnect = false;
        auto marker = std::make_unique<NullSessionMarker>();
        const NullSessionMarker &markerView = *marker;
        SessionGuard guard(power, session, std::move(marker), options);
        QSignalSpy locked(&guard, &SessionGuard::locked);
        guard.setViewerPolicy(true, true);
        QVERIFY(!markerView.read().has_value()); // nothing written, nothing to read back
        guard.setViewerPolicy(false, false);
        QTest::qWait(1200);
        QCOMPARE(session->requests, 0);
        QCOMPARE(locked.size(), 0);
        QCOMPARE(power->calls, (QStringList{u"wake"_s, u"hold"_s, u"release"_s}));
        QVERIFY(!markerView.read().has_value());
    }

    // L6: a connected viewer that stops watching (a minimised client sent Suppress Output) is not a disconnect.
    void aConnectedViewerThatStopsWatchingDoesNotLockButReleasesTheHold()
    {
        Rig rig;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true, true);
        QVERIFY(rig.guard->holdingAwake());
        rig.guard->setViewerPolicy(false, false, true); // minimised: still connected
        QTest::qWait(fast().lockDelayMs * 5);
        QCOMPARE(rig.session->requests, 0);
        QCOMPARE(locked.size(), 0);
        QVERIFY(!rig.guard->holdingAwake());
        QVERIFY(rig.guard->sessionOpen());
        QVERIFY(rig.marker->content.has_value());
        rig.guard->setViewerPolicy(true, true, true); // restored: the hold comes back
        QVERIFY(rig.guard->holdingAwake());
        rig.guard->setViewerPolicy(false, false, false); // really gone
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000);
        QCOMPARE(rig.session->requests, 1);
    }

    void aReconnectInsideTheLockTimerCancelsItWhileNotWatching()
    {
        Rig rig;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true, true);
        rig.guard->setViewerPolicy(false, false, false);
        rig.guard->setViewerPolicy(false, false, true); // connected again, not watching
        QTest::qWait(fast().lockDelayMs * 5);
        QCOMPARE(rig.session->requests, 0);
        QCOMPARE(locked.size(), 0);
        QVERIFY(rig.guard->sessionOpen());
    }

    void aConnectedViewerNeverLocksTheLoginWindowGuardEither()
    {
        auto power = std::make_shared<FakePower>();
        auto session = std::make_shared<FakeSession>();
        SessionGuard::Options options = fast();
        options.lockOnDisconnect = false;
        SessionGuard guard(power, session, std::make_unique<NullSessionMarker>(), options);
        guard.setViewerPolicy(true, true, true);
        guard.setViewerPolicy(false, false, true);
        guard.setViewerPolicy(false, false, false);
        QTest::qWait(fast().lockDelayMs * 5);
        QCOMPARE(session->requests, 0);
    }

    void aFailedMarkerWriteDoesNotStopTheSession()
    {
        Rig rig;
        rig.marker->refuseWrite = true;
        QSignalSpy locked(rig.guard.get(), &SessionGuard::locked);
        rig.guard->setViewerPolicy(true, true);
        QVERIFY(rig.guard->holdingAwake());
        QVERIFY(rig.guard->sessionOpen());
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(locked.size(), 1, 2000); // the lock itself still works
    }

    // ---- the worker ends -----------------------------------------------------------------------------------------------------

    void endingLocksOnceAndOnlyThenCallsDone()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        rig.guard->setViewerPolicy(true, true);
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QVERIFY(!done); // not before the lock shows
        QCOMPARE(rig.session->requests, 1); // at once, no delay
        QTRY_VERIFY_WITH_TIMEOUT(done, 2000);
        QVERIFY(rig.session->locked);
        QVERIFY(!rig.guard->holdingAwake());
        QVERIFY(!rig.marker->content.has_value());
    }

    void endingWithNoSessionCallsDoneAtOnce()
    {
        Rig rig;
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QVERIFY(done);
        QCOMPARE(rig.session->requests, 0); // a worker that never had a viewer locks nothing
    }

    void endingWhileTheDelayedLockIsPendingTakesOverTheLock()
    {
        Rig rig;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false); // the delay is running
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QCOMPARE(rig.session->requests, 1); // now, not after the delay
        QTRY_VERIFY_WITH_TIMEOUT(done, 2000);
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 1); // the cancelled delay did not lock a second time
    }

    void endingAfterAFailedLockStillCallsDone()
    {
        Rig rig;
        rig.session->neverLocks = true;
        rig.guard->setViewerPolicy(true, true);
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 1500); // bounded: one attempt of confirmTimeoutMs
        QCOMPARE(rig.session->requests, 1);
        QVERIFY(rig.marker->content.has_value()); // kept for the next start
    }

    void endingDuringTheDelayedLockUsesOneAttempt()
    {
        Rig rig;
        rig.session->neverLocks = true;
        rig.guard->setViewerPolicy(true, true);
        rig.guard->setViewerPolicy(false, false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000); // the delayed lock is running with three attempts
        bool done = false;
        rig.guard->ending([&] { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 1500); // bounded: no more than the attempt in progress
        QCOMPARE(rig.session->requests, 1); // no further attempt was started for the worker that is ending
    }

    void endingTwiceCallsBothAndLocksOnce()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 80;
        rig.guard->setViewerPolicy(true, true);
        int done = 0;
        rig.guard->ending([&] { ++done; });
        rig.guard->ending([&] { ++done; });
        QTRY_COMPARE_WITH_TIMEOUT(done, 2, 2000);
        QCOMPARE(rig.session->requests, 1);
    }

    // ---- a worker that died during a session ---------------------------------------------------------------------------------

    void recoveryLocksWhenTheMarkerIsFromThisSession()
    {
        Rig rig;
        rig.marker->content = QByteArrayLiteral("boot=1 session=7");
        rig.guard->recoverFromCrash();
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!rig.marker->content.has_value(), 2000);
        QVERIFY(rig.session->locked);
    }

    void recoveryDiscardsAMarkerFromAnotherBootOrLogin()
    {
        Rig rig;
        rig.marker->content = QByteArrayLiteral("boot=0 session=7");
        rig.guard->recoverFromCrash();
        QTest::qWait(200);
        QCOMPARE(rig.session->requests, 0); // someone who just logged in is not locked out
        QVERIFY(!rig.marker->content.has_value());
        rig.marker->content = QByteArrayLiteral("boot=1 session=8");
        rig.guard->recoverFromCrash();
        QTest::qWait(200);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(!rig.marker->content.has_value());
    }

    void recoveryWithLockingOffDoesNotSayItIsLocking()
    {
        SessionGuard::Options options = fast();
        options.lockOnDisconnect = false;
        Rig rig(options);
        rig.marker->content = QByteArrayLiteral("boot=1 session=7");
        s_messages.clear();
        const QtMessageHandler previous = qInstallMessageHandler(collectMessage);
        rig.guard->recoverFromCrash();
        qInstallMessageHandler(previous);
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 0);
        QVERIFY(!rig.marker->content.has_value());
        const QString all = s_messages.join(u'\n');
        QVERIFY2(!all.contains(u"locking this Mac"_s), qPrintable(all));
        QVERIFY2(all.contains(u"locking is off"_s), qPrintable(all));
    }

    void recoveryWithNoMarkerDoesNothing()
    {
        Rig rig;
        rig.guard->recoverFromCrash();
        QTest::qWait(150);
        QCOMPARE(rig.session->requests, 0);
        QCOMPARE(rig.marker->clears, 0);
    }

    void recoveryWithAnUnknownIdentityLocks()
    {
        Rig rig;
        rig.session->id = QByteArray();
        rig.marker->content = QByteArray();
        rig.guard->recoverFromCrash();
        QTRY_COMPARE_WITH_TIMEOUT(rig.session->requests, 1, 2000); // the safe answer when the identity cannot be told
    }

    void recoveryClearsTheMarkerWhateverTheOutcome()
    {
        Rig rig;
        rig.session->neverLocks = true;
        QSignalSpy failed(rig.guard.get(), &SessionGuard::lockFailed);
        rig.marker->content = QByteArrayLiteral("boot=1 session=7");
        rig.guard->recoverFromCrash();
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 3000);
        QVERIFY(!rig.marker->content.has_value()); // a lock that cannot work must not loop across restarts
    }
};

QTEST_GUILESS_MAIN(MacSessionGuardTest)
#include "MacSessionGuardTest.moc"
