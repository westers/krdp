// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSignalSpy>
#include <QTest>

#include <memory>

#include "CaptureSupervisor.h"

using namespace KRdp;

namespace
{
/** A picture of the size a test display has. */
CVPixelBufferRef makePicture()
{
    CVPixelBufferRef buffer = nullptr;
    CVPixelBufferCreate(nullptr, 64, 48, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, nullptr, &buffer);
    return buffer;
}

const FrameSource::Geometry TestGeometry{QSize(64, 48), QRect(0, 0, 32, 24), QStringLiteral("Test")};

/** What a fake stream does is decided by the test through this record; the stream itself only reports to it. */
struct StreamRecord {
    int number = 0;
    int frameRate = 0;
    bool started = false;
    bool stopped = false;
    int snapshots = 0;
    bool snapshotWorks = true;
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
    QList<FrameSource::Failure> failures;
    CaptureSupervisor supervisor;

    explicit Rig(CaptureSupervisor::Timing timing)
        : supervisor(
              [this] {
                  auto record = std::make_shared<StreamRecord>();
                  record->number = int(streams.size()) + 1;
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
            [this](CVPixelBufferRef, const FrameSource::Geometry &) { ++frames; },
            [this](const FrameSource::Failure &failure) { failures.append(failure); });
    }
    StreamRecord &last() { return *streams.last(); }
    void sendFrame(StreamRecord &record)
    {
        CVPixelBufferRef picture = makePicture();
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
        Rig rig(fast());
        rig.start();
        for (int i = 0; i < 12; ++i) { // 12 x 50 ms, far beyond the 200 ms stall limit
            rig.last().events.alive(); // "nothing changed" samples of a static screen
            QTest::qWait(50);
        }
        QCOMPARE(rig.streams.size(), 1);
    }

    void aSilentStreamIsRestarted()
    {
        Rig rig(fast());
        rig.start();
        QTRY_COMPARE_WITH_TIMEOUT(rig.streams.size(), 2, 2000);
        QVERIFY(rig.streams.first()->stopped);
    }

    void withoutAPictureASnapshotIsTaken()
    {
        Rig rig(fast());
        rig.start();
        QTRY_COMPARE(rig.frames, 1);
        QCOMPARE(rig.last().snapshots, 1);
        QTest::qWait(150);
        QCOMPARE(rig.last().snapshots, 1); // one picture is enough
    }

    void aFailedSnapshotIsTriedAgain()
    {
        Rig rig(fast());
        rig.start();
        rig.last().snapshotWorks = false;
        QTRY_VERIFY(rig.last().snapshots >= 2);
        QCOMPARE(rig.frames, 0);
        rig.last().snapshotWorks = true;
        QTRY_COMPARE(rig.frames, 1);
    }

    void resendDeliversTheNewestPictureAgain()
    {
        Rig rig(fast());
        rig.start();
        rig.sendFrame(rig.last());
        QCOMPARE(rig.frames, 1);
        rig.supervisor.resend();
        QCOMPARE(rig.frames, 2);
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
        Rig rig(timing);
        rig.start();
        rig.sendFrame(rig.last());
        for (int i = 0; i < 4; ++i) {
            rig.supervisor.displayChanged();
            QTest::qWait(10);
        }
        QTRY_COMPARE(rig.streams.size(), 2);
        rig.last().events.alive(); // the new stream lives, it is only quiet
        QTest::qWait(80);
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
        Rig rig(fast());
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
