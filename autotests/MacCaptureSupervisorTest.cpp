// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <memory>

#include "CaptureSupervisor.h"

using namespace KRdp;

namespace
{
/** A picture of the size a test display has. */
CVPixelBufferRef makePicture(int tag = 0)
{
    CVPixelBufferRef buffer = nullptr;
    CVPixelBufferCreate(nullptr, 64, 48, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, nullptr, &buffer);
    CVPixelBufferLockBaseAddress(buffer, 0);
    *static_cast<unsigned char *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0)) = static_cast<unsigned char>(tag);
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    return buffer;
}

/** The tag a test picture was made with. */
int tagOf(CVPixelBufferRef buffer)
{
    CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    const int tag = *static_cast<unsigned char *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0));
    CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    return tag;
}

const FrameSource::Geometry TestGeometry{QSize(64, 48), QRect(0, 0, 32, 24), QStringLiteral("Test")};

/** What a fake stream does is decided by the test through this record; the stream itself only reports to it. */
struct StreamRecord {
    int frameRate = 0;
    bool started = false;
    bool stopped = false;
    int snapshots = 0;
    bool snapshotWorks = true;
    QList<bool> showsCursor; ///< every setShowsCursor() call, in order
    ScreenStream::Events events;
};

class FakeStream final : public ScreenStream
{
public:
    explicit FakeStream(std::shared_ptr<StreamRecord> record)
        : m_record(std::move(record))
    {
    }
    void start(int frameRate, Events events) override
    {
        m_record->started = true;
        m_record->frameRate = frameRate;
        m_record->events = std::move(events);
    }
    void stop() override { m_record->stopped = true; }
    void setShowsCursor(bool shows) override { m_record->showsCursor.append(shows); }
    void snapshot(Snapshot done) override
    {
        ++m_record->snapshots;
        if (!m_record->snapshotWorks) {
            done(nullptr, {});
            return;
        }
        CVPixelBufferRef picture = makePicture();
        done(picture, TestGeometry);
        CVPixelBufferRelease(picture);
    }

private:
    std::shared_ptr<StreamRecord> m_record;
};

struct Rig {
    QList<std::shared_ptr<StreamRecord>> streams;
    int frames = 0;
    QList<int> tags; ///< the tag of every picture the frame callback got
    QList<FrameSource::Failure> failures;
    bool snapshotsWork = true; ///< what a new stream's snapshots do
    CaptureSupervisor supervisor;

    explicit Rig(CaptureSupervisor::Timing timing)
        : supervisor(
              [this] {
                  auto record = std::make_shared<StreamRecord>();
                  record->snapshotWorks = snapshotsWork;
                  streams.append(record);
                  return std::make_unique<FakeStream>(record);
              },
              timing)
    {
    }
    void start(int frameRate = 60)
    {
        supervisor.start(
            frameRate,
            [this](CVPixelBufferRef image, const FrameSource::Geometry &) {
                ++frames;
                tags.append(tagOf(image));
            },
            [this](const FrameSource::Failure &failure) { failures.append(failure); });
    }
    StreamRecord &last() { return *streams.last(); }
    void sendFrame(StreamRecord &record, int tag = 0)
    {
        CVPixelBufferRef picture = makePicture(tag);
        record.events.frame(picture, TestGeometry);
        CVPixelBufferRelease(picture);
    }
};

/** Fast timers: the logic is the same, the test is short. */
CaptureSupervisor::Timing fast()
{
    CaptureSupervisor::Timing timing;
    timing.initialFrameMs = 60;
    timing.stallMs = 200;
    timing.settleMs = 40;
    timing.restartMinMs = 20;
    timing.restartMaxMs = 80;
    timing.maxFailures = 3;
    return timing;
}
}

class MacCaptureSupervisorTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void geometryHasEvenPixelsAndKeepsThePoints()
    {
        const auto geometry = makeGeometry(QRect(-1920, 0, 1920, 1080), QSize(3841, 2161), 7);
        QCOMPARE(geometry.pixels, QSize(3840, 2160));
        QCOMPARE(geometry.points, QRect(-1920, 0, 1920, 1080));
        QCOMPARE(geometry.name, QStringLiteral("Display 7"));
    }

    void startsOneStreamAndForwardsItsPictures()
    {
        Rig rig(fast());
        rig.start(30);
        QCOMPARE(rig.streams.size(), 1);
        QVERIFY(rig.last().started);
        QCOMPARE(rig.last().frameRate, 30);
        rig.sendFrame(rig.last());
        rig.sendFrame(rig.last());
        QCOMPARE(rig.frames, 2);
    }

    void aStreamThatStoppedIsReplacedAndTheReasonIsLoggedOnce()
    {
        Rig rig(fast());
        rig.start();
        rig.last().events.stopped(QStringLiteral("the display went away"), false);
        QTRY_COMPARE(rig.streams.size(), 2);
        QVERIFY(rig.streams.first()->stopped);
        rig.last().events.stopped(QStringLiteral("the display went away"), false);
        QTRY_COMPARE(rig.streams.size(), 3);
        QCOMPARE(rig.failures.size(), 1); // the same reason twice: reported once
        QCOMPARE(rig.failures.first().kind, FrameSource::Failure::Kind::Transient);
    }

    void aDeniedPermissionIsFatalAndNotRetried()
    {
        Rig rig(fast());
        rig.start();
        rig.last().events.stopped(QStringLiteral("the user declined"), true);
        QCOMPARE(rig.failures.size(), 1);
        QCOMPARE(rig.failures.first().kind, FrameSource::Failure::Kind::PermissionDenied);
        QTest::qWait(150);
        QCOMPARE(rig.streams.size(), 1);
    }

    void aStreamThatKeepsFailingGivesUp()
    {
        Rig rig(fast());
        rig.start();
        for (int i = 0; i < 4; ++i) {
            QTRY_COMPARE(rig.streams.size(), i + 1);
            rig.last().events.stopped(QStringLiteral("failure %1").arg(i), false);
        }
        QVERIFY(!rig.failures.isEmpty());
        QCOMPARE(rig.failures.last().kind, FrameSource::Failure::Kind::Fatal);
        QTest::qWait(150);
        QCOMPARE(rig.streams.size(), 4); // maxFailures restarts, then nothing more
    }

    void aSignOfLifeResetsTheFailureCount()
    {
        Rig rig(fast());
        rig.start();
        for (int i = 0; i < 6; ++i) {
            QTRY_COMPARE(rig.streams.size(), i + 1);
            rig.last().events.alive();
            rig.last().events.stopped(QStringLiteral("failure %1").arg(i), false);
        }
        QTRY_COMPARE(rig.streams.size(), 7);
        for (const auto &failure : rig.failures) QVERIFY(failure.kind != FrameSource::Failure::Kind::Fatal);
    }

    void aQuietButLivingStreamIsLeftAlone()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 600;
        timing.initialFrameMs = 5000;
        Rig rig(timing);
        rig.start();
        for (int i = 0; i < 24; ++i) { // 24 x 50 ms = 1.2 s, twice the stall limit, each gap 12 x shorter than it
            rig.last().events.alive(); // "nothing changed" samples of a static screen
            QTest::qWait(50);
        }
        QCOMPARE(rig.streams.size(), 1);
    }

    void aSilentStreamIsRestarted()
    {
        Rig rig(fast());
        rig.snapshotsWork = false; // silent, and the screen cannot be read either
        rig.start();
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 2000);
        QVERIFY(rig.streams.first()->stopped);
    }

    void withoutAPictureASnapshotIsTaken()
    {
        Rig rig(fast());
        rig.start();
        QTRY_COMPARE_WITH_TIMEOUT(rig.frames, 1, 1000);
        QVERIFY(rig.last().snapshots >= 1);
        QTest::qWait(300);
        QCOMPARE(rig.streams.size(), 1); // the snapshots keep the silent stream from being restarted
    }

    void aStreamThatSentOnePictureAndWentSilentKeepsBeingSnapshotted()
    {
        CaptureSupervisor::Timing timing = fast(); // quiet time 60 ms, stall 200 ms
        timing.stallMs = 600;
        timing.initialFrameMs = 60;
        Rig rig(timing);
        rig.start();
        rig.sendFrame(rig.last(), 7); // the one sample of an untouched desktop
        QTest::qWait(1800); // three stall intervals of silence
        QVERIFY(rig.last().snapshots >= 3);
        QCOMPARE(rig.streams.size(), 1);
        QVERIFY(!rig.streams.first()->stopped);
        QVERIFY(rig.failures.isEmpty());
        QVERIFY(rig.frames >= 3);
    }

    void onceTheStreamSentAPictureASnapshotIsNotForwardedButTheStreamPictureIs()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 600;
        Rig rig(timing);
        rig.start();
        rig.sendFrame(rig.last(), 7);
        QTRY_VERIFY_WITH_TIMEOUT(rig.last().snapshots >= 2, 1500);
        QTRY_VERIFY_WITH_TIMEOUT(rig.frames >= 3, 1500);
        for (const int tag : rig.tags) QCOMPARE(tag, 7); // never the snapshot's picture (tag 0)
    }

    void aSilentStreamWhoseSnapshotsFailAfterOnePictureIsRestarted()
    {
        Rig rig(fast()); // stall 200 ms
        rig.start();
        rig.sendFrame(rig.last(), 7);
        rig.last().snapshotWorks = false;
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 2000);
        QVERIFY(rig.streams.first()->stopped);
    }

    void showsCursorReachesTheStreamAndDropsTheKeptPicture()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 6000;
        Rig rig(timing);
        rig.start();
        rig.sendFrame(rig.last(), 7);
        QCOMPARE(rig.frames, 1);
        rig.supervisor.setShowsCursor(true); // already so: nothing happens
        QVERIFY(rig.last().showsCursor.isEmpty());
        rig.supervisor.setShowsCursor(false);
        QCOMPARE(rig.last().showsCursor, QList<bool>{false});
        rig.supervisor.setShowsCursor(false); // no change, no second call
        QCOMPARE(rig.last().showsCursor.size(), 1);
        const int before = rig.last().snapshots;
        rig.supervisor.resend(); // the kept picture was taken with the pointer: a fresh snapshot is taken instead
        QCOMPARE(rig.last().snapshots, before + 1);
    }

    void aRestartedStreamKeepsTheCursorMode()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 6000;
        Rig rig(timing);
        rig.start();
        QVERIFY(rig.last().showsCursor.isEmpty()); // default mode: the new stream is not told anything
        rig.supervisor.setShowsCursor(false);
        rig.last().events.stopped(QStringLiteral("test restart"), false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 3000);
        QCOMPARE(rig.last().showsCursor, QList<bool>{false}); // told before it opens
        rig.supervisor.setShowsCursor(true);
        QCOMPARE(rig.last().showsCursor, (QList<bool>{false, true}));
        rig.last().events.stopped(QStringLiteral("test restart"), false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 3, 3000);
        QVERIFY(rig.last().showsCursor.isEmpty());
    }

    void aFailedFlagChangeRestartsTheStream()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 6000;
        Rig rig(timing);
        rig.start();
        rig.supervisor.setShowsCursor(false);
        rig.supervisor.setShowsCursor(true);
        // The real stream reports a failed updateConfiguration as a stop: the new stream must come up with the pointer drawn.
        rig.streams.first()->events.stopped(QStringLiteral("the cursor setting could not be changed"), false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 3000);
        QVERIFY(rig.last().showsCursor.isEmpty());
    }

    void aFailedSnapshotIsTriedAgain()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 2000; // far above the retry gap, so no restart can interfere on a slow machine
        Rig rig(timing);
        rig.start();
        rig.last().snapshotWorks = false;
        QTRY_VERIFY(rig.last().snapshots >= 2);
        QCOMPARE(rig.frames, 0);
        rig.last().snapshotWorks = true;
        QTRY_COMPARE(rig.frames, 1);
    }

    void aNewStreamTakesItsFirstSnapshotAfterTheInitialTime()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 6000; // quiet time 2000 ms: a first snapshot after that long would mean the interval leaked
        Rig rig(timing);
        rig.start();
        QTRY_COMPARE(rig.frames, 1); // snapshot at 60 ms; the quiet interval (2000 ms) is armed now
        rig.last().events.stopped(QStringLiteral("test restart"), false);
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(rig.last().snapshots >= 1, 800);
    }

    void resendDeliversTheNewestPictureAgain()
    {
        Rig rig(fast());
        rig.start();
        rig.sendFrame(rig.last(), 1);
        rig.sendFrame(rig.last(), 2);
        QCOMPARE(rig.frames, 2);
        rig.supervisor.resend();
        QCOMPARE(rig.frames, 3);
        QCOMPARE(rig.tags, (QList<int>{1, 2, 2})); // the newest one, not the first
        QCOMPARE(rig.last().snapshots, 0);
    }

    void resendWithoutAPictureTakesASnapshot()
    {
        Rig rig(fast());
        rig.start();
        rig.supervisor.resend();
        QCOMPARE(rig.frames, 1);
        QCOMPARE(rig.last().snapshots, 1);
    }

    void aBurstOfDisplayChangesIsOneRestart()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.initialFrameMs = 5000; // no automatic snapshot: this test asks for the new picture itself
        timing.stallMs = 2000;
        timing.settleMs = 200;
        Rig rig(timing);
        rig.start();
        rig.sendFrame(rig.last());
        for (int i = 0; i < 4; ++i) {
            rig.supervisor.displayChanged();
            QTest::qWait(20); // each gap a tenth of the settle time
        }
        QTRY_COMPARE(rig.streams.size(), 2);
        rig.last().events.alive(); // the new stream lives, it is only quiet
        QTest::qWait(500); // 2.5 x the settle time
        QCOMPARE(rig.streams.size(), 2); // one restart for the whole burst
        QCOMPARE(rig.last().snapshots, 0);
        // The old picture may have another size now: it is not offered again, the new stream is asked for one.
        const int before = rig.frames;
        rig.supervisor.resend();
        QCOMPARE(rig.last().snapshots, 1); // would be 0 (and the old picture sent) if forgetPicture() were missing
        QCOMPARE(rig.frames, before + 1);
    }

    void whatAnOldStreamStillReportsIsIgnored()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.initialFrameMs = 5000; // the new stream must not take a picture of its own meanwhile
        timing.stallMs = 5000;
        Rig rig(timing);
        rig.start();
        const auto oldStream = rig.streams.first();
        rig.supervisor.displayChanged();
        QTRY_COMPARE(rig.streams.size(), 2);
        CVPixelBufferRef picture = makePicture();
        oldStream->events.frame(picture, TestGeometry);
        CVPixelBufferRelease(picture);
        oldStream->events.stopped(QStringLiteral("late"), true);
        QCOMPARE(rig.frames, 0);
        QVERIFY(rig.failures.isEmpty());
    }

    void startingAgainChangesTheFrameRateThroughANewStream()
    {
        Rig rig(fast());
        rig.start(60);
        rig.start(15);
        QCOMPARE(rig.streams.size(), 2);
        QCOMPARE(rig.last().frameRate, 15);
        QVERIFY(rig.streams.first()->stopped);
    }

    void aPendingRestartDoesNotKillAStreamOpenedMeanwhile()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.initialFrameMs = 5000;
        timing.stallMs = 5000;
        timing.restartMinMs = 300;
        timing.restartMaxMs = 300;
        timing.settleMs = 20;
        Rig rig(timing);
        rig.start();
        rig.last().events.stopped(QStringLiteral("gone"), false); // a restart is due in 300 ms
        rig.supervisor.displayChanged(); // the display settles first and opens the stream itself
        QTRY_COMPARE(rig.streams.size(), 2);
        QTest::qWait(800); // well beyond the old restart's due time
        QCOMPARE(rig.streams.size(), 2);
        QVERIFY(!rig.last().stopped);
    }

    void aPendingRestartDoesNotKillAStreamStartedAgain()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.initialFrameMs = 5000;
        timing.stallMs = 5000;
        timing.restartMinMs = 300;
        timing.restartMaxMs = 300;
        Rig rig(timing);
        rig.start(60);
        rig.last().events.stopped(QStringLiteral("gone"), false);
        rig.start(15);
        QCOMPARE(rig.streams.size(), 2);
        QTest::qWait(800);
        QCOMPARE(rig.streams.size(), 2);
        QVERIFY(!rig.last().stopped);
        QCOMPARE(rig.supervisor.streamsOpened(), 2);
    }

    void theRestartPauseDoublesUpToItsLimit()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.initialFrameMs = 5000;
        timing.stallMs = 5000;
        timing.restartMinMs = 100;
        timing.restartMaxMs = 400;
        timing.maxFailures = 10;
        Rig rig(timing);
        rig.start();
        QElapsedTimer clock;
        QList<qint64> pauses;
        for (int i = 0; i < 5; ++i) {
            QTRY_COMPARE(rig.streams.size(), i + 1);
            clock.restart();
            rig.last().events.stopped(QStringLiteral("failure %1").arg(i), false);
            QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), i + 2, 3000);
            pauses.append(clock.elapsed());
        }
        // Pauses of 100, 200, 400, 400, 400 ms: every pause at least its nominal length, none far beyond it.
        const QList<int> nominal{100, 200, 400, 400, 400};
        for (int i = 0; i < nominal.size(); ++i) {
            QVERIFY2(pauses[i] >= nominal[i] - 5, qPrintable(QStringLiteral("pause %1 was %2 ms").arg(i).arg(pauses[i])));
            QVERIFY2(pauses[i] < nominal[i] + 300, qPrintable(QStringLiteral("pause %1 was %2 ms").arg(i).arg(pauses[i])));
        }
    }

    void aSilentStreamWhoseSnapshotsSucceedIsLeftAlone()
    {
        CaptureSupervisor::Timing timing = fast();
        timing.stallMs = 600; // a real static screen: the stream says nothing, the snapshots work
        Rig rig(timing);
        rig.start();
        QTest::qWait(1800); // three stall intervals
        QCOMPARE(rig.supervisor.streamsOpened(), 1);
        QCOMPARE(rig.streams.size(), 1);
        QVERIFY(!rig.streams.first()->stopped);
        QVERIFY(rig.frames >= 3); // pictures keep coming through the snapshots
        QVERIFY(rig.failures.isEmpty());
    }

    void aSilentStreamWhoseSnapshotsFailTooEndsInFatal()
    {
        Rig rig(fast()); // maxFailures 3
        rig.snapshotsWork = false;
        rig.start();
        QTRY_VERIFY_WITH_TIMEOUT(!rig.failures.isEmpty() && rig.failures.last().kind == FrameSource::Failure::Kind::Fatal, 6000);
        const int opened = rig.streams.size();
        QCOMPARE(opened, 4); // the first stream plus maxFailures restarts
        QTest::qWait(400);
        QCOMPARE(rig.streams.size(), opened);
    }

    void aSnapshotDoesNotResetTheFailureCount()
    {
        Rig rig(fast()); // maxFailures 3; the snapshots work, the streams keep dying
        rig.start();
        for (int i = 0; i < 4; ++i) {
            QTRY_COMPARE(rig.streams.size(), i + 1);
            QTRY_VERIFY_WITH_TIMEOUT(rig.frames >= i + 1, 1000); // a snapshot picture arrived for this stream
            rig.last().events.stopped(QStringLiteral("failure %1").arg(i), false);
        }
        QCOMPARE(rig.failures.last().kind, FrameSource::Failure::Kind::Fatal);
    }

    void aReasonThatComesBackAfterARecoveryIsReportedAgain()
    {
        Rig rig(fast());
        rig.start();
        rig.last().events.stopped(QStringLiteral("the display went away"), false);
        QTRY_COMPARE(rig.streams.size(), 2);
        rig.last().events.alive(); // recovered
        rig.last().events.stopped(QStringLiteral("the display went away"), false);
        QTRY_COMPARE(rig.streams.size(), 3);
        QCOMPARE(rig.failures.size(), 2);
    }

    void resendMayStopTheSupervisorFromItsCallback()
    {
        Rig rig(fast());
        int calls = 0;
        rig.supervisor.start(
            60,
            [&](CVPixelBufferRef image, const FrameSource::Geometry &) {
                ++calls;
                if (calls == 2) {
                    rig.supervisor.stop(); // releases the kept picture while it is being handed out
                    QCOMPARE(tagOf(image), 7); // still readable
                }
            },
            [](const FrameSource::Failure &) {});
        rig.sendFrame(rig.last(), 7);
        rig.supervisor.resend();
        QCOMPARE(calls, 2);
    }

    void stopClosesTheStreamAndSilencesEverything()
    {
        Rig rig(fast());
        rig.start();
        rig.supervisor.stop();
        QVERIFY(rig.last().stopped);
        QTest::qWait(300);
        QCOMPARE(rig.streams.size(), 1);
        QCOMPARE(rig.frames, 0);
    }
};

QTEST_GUILESS_MAIN(MacCaptureSupervisorTest)
#include "MacCaptureSupervisorTest.moc"
