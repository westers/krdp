// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include "ConsoleWorkerWire.h"
#include "LocalPair.h"
#include "MacSessionFakes.h"
#include "MacWorker.h"
#include "SessionGuard.h"

using namespace KRdp;
using namespace KRdpFakes;
namespace Wire = KRdp::ConsoleWorkerWire;

namespace
{
/** A source the test drives: it never delivers a picture, it only fails when told to, and counts its starts. */
class FailingSource : public FrameSource
{
public:
    int starts = 0;
    Failed failed;
    void start(int, Frame, Failed newFailed) override
    {
        ++starts;
        failed = std::move(newFailed);
    }
    void stop() override {}
    void fail(FrameSource::Failure::Kind kind) { failed({kind, QStringLiteral("test")}); }
};

class NoInput : public InputSink
{
public:
    void inject(const Wire::Input &, const QPointF &) override {}
    void releaseAll() override {}
};

struct Rig {
    QTemporaryDir directory;
    QLocalSocket broker;
    std::shared_ptr<FakePower> power = std::make_shared<FakePower>();
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>();
    std::shared_ptr<MarkerState> marker = std::make_shared<MarkerState>();
    std::shared_ptr<SessionGuard> guard;
    FailingSource *source = nullptr;
    std::unique_ptr<MacWorker> worker;
    quint64 revision = 0;

    explicit Rig(bool withGuard = true)
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        auto owned = std::make_unique<FailingSource>();
        source = owned.get();
        worker = std::make_unique<MacWorker>(std::move(owned), std::make_unique<NoInput>(), Wire::EncoderCaps{});
        worker->setIdleRetryInterval(50);
        if (withGuard) {
            guard = std::make_shared<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), fast());
            worker->setSessionGuard(guard);
        }
        worker->start(pair.client, 501);
    }
    void policy(bool active, bool wake) { broker.write(Wire::frame(Wire::DisplayPolicy{++revision, active, wake})); }
};
}

class MacWorkerWakeLockTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theBrokersPolicyReachesTheGuard()
    {
        Rig rig;
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        QVERIFY(rig.guard->holdingAwake());
        rig.policy(false, false);
        QTRY_VERIFY(!rig.guard->viewerActive());
    }

    void aStaleDisplayPolicyChangesNothing()
    {
        Rig rig;
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{5, true, true}));
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{3, false, false})); // older revision
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{5, false, false})); // same revision again
        QTest::qWait(200);
        QVERIFY(rig.guard->viewerActive());
        QCOMPARE(rig.session->requests, 0);
    }

    void aMalformedDisplayPolicyEndsTheWorker()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::DisplayPolicy, QByteArray(3, 'x')));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void anIdleWorkerWithoutAScreenKeepsWaitingInsteadOfEnding()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.policy(false, false); // the broker has spoken: nobody watches
        QTRY_VERIFY(!rig.guard->viewerActive()); // the worker has really processed the record
        const int starts = rig.source->starts;
        rig.source->fail(FrameSource::Failure::Kind::Fatal); // the display is asleep and capture gave up
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > starts, 2000); // tried again by itself
        const int retried = rig.source->starts;
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > retried, 2000);
        QCOMPARE(finished.size(), 0); // never ended: launchd has nothing to flap
    }

    void aViewerWakesTheIdleWorkerAtOnce()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.policy(false, false);
        QTRY_VERIFY(!rig.guard->viewerActive()); // the worker has really processed the record
        QTRY_VERIFY(!rig.guard->holdingAwake()); // the lock fell due and the hold is gone: a new viewer wakes the display again
        rig.worker->setIdleRetryInterval(60000); // the timer would not fire in this test
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QCOMPARE(finished.size(), 0);
        const int starts = rig.source->starts;
        rig.power->calls.clear();
        rig.policy(true, true);
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > starts, 1000);
        QVERIFY(rig.power->calls.contains(QStringLiteral("wake")));
    }

    void aFatalSourceWithAViewerStillEndsTheWorker()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 4000);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void aFatalSourceBeforeAnyPolicyStillEndsTheWorker()
    {
        Rig rig; // no DisplayPolicy seen: the old rule stands
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
    }

    void aWorkerThatHadAViewerLocksBeforeItReportsFinished()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        QTest::qWait(30);
        QCOMPARE(finished.size(), 0); // the lock is not confirmed yet
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QVERIFY(rig.session->locked);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void aWorkerThatNeverHadAViewerDoesNotLockWhenItEnds()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(rig.session->requests, 0);
    }

    void aWorkerWithoutAGuardEndsAsBefore()
    {
        Rig rig(false);
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true); // ignored, as before
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 0);
    }

    void anIdleRetryDoesNotRestartACaptureStillStarting()
    {
        Rig rig;
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.policy(false, false);
        QTRY_VERIFY(!rig.guard->viewerActive());
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > 1, 2000); // one retry, then it is starting and nothing fails
        const int starts = rig.source->starts;
        QTest::qWait(250); // five intervals: a repeating timer would have started it again
        QCOMPARE(rig.source->starts, starts);
    }

    void aPolicyThatWantsWakeWithoutAViewerEndsTheWorker()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(false, true); // not a policy the broker sends
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void aViewerArrivingDuringAnIdleRetryStartIsRetriedOnceAtOnce()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.policy(false, false);
        QTRY_VERIFY(!rig.guard->viewerActive());
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        const int failedAt = rig.source->starts;
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > failedAt, 2000); // the idle retry start is now in progress
        rig.policy(true, true); // the viewer arrives while it starts: nothing restarts it
        QTRY_VERIFY(rig.guard->viewerActive());
        const int inProgress = rig.source->starts;
        rig.source->fail(FrameSource::Failure::Kind::Fatal); // that start gives up while the display is still waking
        QCOMPARE(rig.source->starts, inProgress + 1); // looked for the screen again at once
        QCOMPARE(finished.size(), 0);
    }

    void aSecondFailureWithAViewerStillEndsTheWorker()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.policy(false, false);
        QTRY_VERIFY(!rig.guard->viewerActive());
        rig.source->fail(FrameSource::Failure::Kind::Fatal);
        const int failedAt = rig.source->starts;
        QTRY_VERIFY_WITH_TIMEOUT(rig.source->starts > failedAt, 2000);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.source->fail(FrameSource::Failure::Kind::Fatal); // the one immediate retry
        rig.source->fail(FrameSource::Failure::Kind::Fatal); // and its own budget is spent too
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 4000);
        QCOMPARE(finished.first().first().toInt(), 1);
    }

    void aPolicyAfterTheWorkerFinishedWakesAndHoldsNothing()
    {
        Rig rig;
        rig.session->showsLockedAfterMs = 100;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.policy(true, true);
        QTRY_VERIFY(rig.guard->viewerActive());
        rig.power->calls.clear();
        // Defensive regression check: if handle() is ever reached after finish() (the guard has ended the session while the lock is
        // still being confirmed), it must not reopen the session. The test does not claim the socket delivers a record after finish().
        rig.broker.write(Wire::frame(Wire::Kind::Stop));
        rig.broker.flush();
        QTest::qWait(20);
        QCOMPARE(finished.size(), 0); // finish() has run, the lock is still being confirmed
        rig.broker.write(Wire::frame(Wire::DisplayPolicy{++rig.revision, true, true}));
        rig.broker.flush();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QTest::qWait(150);
        QVERIFY(!rig.power->calls.contains(QStringLiteral("wake")));
        QVERIFY(!rig.power->calls.contains(QStringLiteral("hold")));
        QVERIFY(!rig.guard->viewerActive());
        QVERIFY(!rig.marker->content.has_value());
    }

    void aMarkerFromTheLastSessionLocksAtStart()
    {
        QTemporaryDir directory;
        auto power = std::make_shared<FakePower>();
        auto session = std::make_shared<FakeSession>();
        auto marker = std::make_shared<MarkerState>();
        marker->content = session->id; // the previous worker died with a session open
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QLocalSocket broker;
        broker.setSocketDescriptor(pair.server);
        MacWorker worker(std::make_unique<FailingSource>(), std::make_unique<NoInput>(), Wire::EncoderCaps{});
        worker.setSessionGuard(std::make_shared<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), fast()));
        worker.start(pair.client, 501);
        QTRY_COMPARE_WITH_TIMEOUT(session->requests, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!marker->content.has_value(), 2000);
    }
    void aWorkerToldNotToRecoverDoesNotLockForAStaleMarker()
    {
        // The worker process runs recovery once, before its first try; later tries (refused by the broker) must not lock again.
        QTemporaryDir directory;
        auto power = std::make_shared<FakePower>();
        auto session = std::make_shared<FakeSession>();
        auto marker = std::make_shared<MarkerState>();
        marker->content = session->id;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QLocalSocket broker;
        broker.setSocketDescriptor(pair.server);
        MacWorker worker(std::make_unique<FailingSource>(), std::make_unique<NoInput>(), Wire::EncoderCaps{});
        worker.setSessionGuard(std::make_shared<SessionGuard>(power, session, std::make_unique<FakeMarker>(marker), fast()));
        worker.setRecoverFromCrash(false);
        worker.start(pair.client, 501);
        QTest::qWait(500);
        QCOMPARE(session->requests, 0);
        QVERIFY(marker->content.has_value());
    }
};

QTEST_GUILESS_MAIN(MacWorkerWakeLockTest)
#include "MacWorkerWakeLockTest.moc"
