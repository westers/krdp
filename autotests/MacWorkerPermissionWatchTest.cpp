// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>

#include "ConsoleWorkerWire.h"
#include "LocalPair.h"
#include "MacWorker.h"
#include "Permissions.h"
#include "TestPatternSource.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;

namespace
{
constexpr int Interval = 100; // ms; every positive wait below is at least 30 times this, every negative wait covers 5 intervals

class FakePermissions final : public Permissions
{
public:
    PermissionState state{true, true};
    mutable int checks = 0;
    PermissionState check() const override
    {
        ++checks;
        return state;
    }
    void request(PermissionKind) override {}
};

/** Answers the asynchronous probe by script, like the real probe child: later, and possibly "could not tell". */
class ProbingPermissions final : public Permissions
{
public:
    std::optional<bool> answer = true;
    int probes = 0;
    bool answerNever = false; // a probe that never completes
    PermissionState check() const override { return {true, true}; }
    void request(PermissionKind) override {}
    void probeAccessibility(std::function<void(std::optional<bool>)> done) override
    {
        ++probes;
        if (answerNever) return;
        QTimer::singleShot(10, [done = std::move(done), a = answer] { done(a); });
    }
};

class CountingInput final : public InputSink
{
public:
    explicit CountingInput(std::shared_ptr<int> releases)
        : m_releases(std::move(releases))
    {
    }
    void inject(const Wire::Input &, const QPointF &) override {}
    void releaseAll() override { ++*m_releases; }

private:
    std::shared_ptr<int> m_releases;
};

struct Rig {
    QTemporaryDir directory;
    QLocalSocket broker;
    Wire::Deframer deframer;
    std::shared_ptr<FakePermissions> permissions = std::make_shared<FakePermissions>();
    std::shared_ptr<int> releases = std::make_shared<int>(0);
    std::unique_ptr<MacWorker> worker;
    bool m_refused = false;

    Rig()
    {
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        broker.setSocketDescriptor(pair.server);
        worker = std::make_unique<MacWorker>(std::make_unique<TestPatternSource>(QSize(640, 480)), std::make_unique<CountingInput>(releases), Wire::EncoderCaps{});
        worker->setPermissions(permissions);
        worker->setPermissionRecheckInterval(Interval);
        worker->start(pair.client, 501);
    }
    /** True once the broker side has read the permission refusal for Accessibility. */
    bool sawAccessibilityRefusal()
    {
        // QTRY_VERIFY evaluates its condition again after it succeeds, so the answer is remembered rather than consumed with the record.
        deframer.feed(broker.readAll());
        while (const auto record = deframer.next()) {
            if (record->kind == Wire::Kind::Error && record->payload == QByteArray(Wire::PermissionMissingError.data(), Wire::PermissionMissingError.size()) + ": accessibility") m_refused = true;
        }
        return m_refused;
    }
};
}

class MacWorkerPermissionWatchTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void revokingAccessibilityEndsTheSessionWithThePermissionRefusal()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(rig.permissions->checks >= 2); // it is being watched
        QCOMPARE(finished.size(), 0);
        rig.permissions->state.accessibility = false;
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QCOMPARE(finished.first().first().toInt(), 1); // launchd restarts the worker
        QTRY_VERIFY(rig.sawAccessibilityRefusal());
    }

    void aGrantedPermissionKeepsTheSessionAlive()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(rig.permissions->checks >= 3);
        QTest::qWait(5 * Interval);
        QCOMPARE(finished.size(), 0);
        QVERIFY(!rig.sawAccessibilityRefusal());
    }

    void revokingReleasesWhatIsHeld()
    {
        Rig rig;
        QTRY_VERIFY(rig.permissions->checks >= 1);
        QCOMPARE(*rig.releases, 0);
        rig.permissions->state.accessibility = false;
        QTRY_VERIFY_WITH_TIMEOUT(*rig.releases >= 1, 3000); // finish() releases every key and button
    }

    void aLostScreenRecordingPermissionIsNotThisChecksBusiness()
    {
        Rig rig;
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        rig.permissions->state.screenRecording = false; // capture failure ends the session through sourceFailed, not here
        QTRY_VERIFY(rig.permissions->checks >= 3);
        QTest::qWait(5 * Interval);
        QCOMPARE(finished.size(), 0);
    }

    void aProbeThatSaysNotTrustedEndsTheSession()
    {
        Rig rig;
        auto probing = std::make_shared<ProbingPermissions>();
        rig.worker->setPermissions(probing);
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(probing->probes >= 1);
        QCOMPARE(finished.size(), 0);
        probing->answer = false;
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
        QTRY_VERIFY(rig.sawAccessibilityRefusal());
    }

    void aProbeThatCannotTellChangesNothing()
    {
        Rig rig;
        auto probing = std::make_shared<ProbingPermissions>();
        probing->answer = std::nullopt;
        rig.worker->setPermissions(probing);
        QSignalSpy finished(rig.worker.get(), &MacWorker::finished);
        QTRY_VERIFY(probing->probes >= 3);
        QTest::qWait(5 * Interval);
        QCOMPARE(finished.size(), 0);
        QVERIFY(!rig.sawAccessibilityRefusal());
    }

    void onlyOneProbeRunsAtATime()
    {
        Rig rig;
        auto probing = std::make_shared<ProbingPermissions>();
        probing->answerNever = true;
        rig.worker->setPermissions(probing);
        QTest::qWait(8 * Interval);
        QCOMPARE(probing->probes, 1);
    }

    void theDefaultRecheckIsThreeSeconds()
    {
        QCOMPARE(MacWorker::PermissionRecheckMs, 3000);
    }
};

QTEST_GUILESS_MAIN(MacWorkerPermissionWatchTest)
#include "MacWorkerPermissionWatchTest.moc"
