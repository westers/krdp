// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>
#include <QThread>

#include <atomic>
#include <memory>
#include <thread>

#include "OwnerGate.h"

using namespace KRdp;

class MacOwnerGateTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void workPostedFromAnotherThreadRunsLaterOnTheOwnersThread()
    {
        QObject owner;
        OwnerGate gate(&owner);
        std::atomic<bool> ran{false};
        QThread *where = nullptr;
        std::thread([&] { gate.post([&] { where = QThread::currentThread(); ran = true; }); }).join();
        QVERIFY(!ran); // queued: nothing ran in the posting thread
        QTRY_VERIFY(ran);
        QCOMPARE(where, QThread::currentThread());
    }

    void nothingIsPostedAfterDetach()
    {
        QObject owner;
        OwnerGate gate(&owner);
        int ran = 0;
        QVERIFY(gate.post([&] { ++ran; }));
        gate.detach();
        QVERIFY(!gate.post([&] { ++ran; }));
        QTRY_COMPARE(ran, 1); // what was posted before detach() still runs while the owner lives
        QTest::qWait(30);
        QCOMPARE(ran, 1);
    }

    // The capture queue keeps delivering while the stream is torn down: once detached and destroyed, no work may run.
    void aLateThreadNeverReachesADestroyedOwner()
    {
        auto owner = std::make_unique<QObject>();
        OwnerGate gate(owner.get());
        std::atomic<bool> ownerGone{false};
        std::atomic<bool> stop{false};
        std::atomic<int> accepted{0};
        std::atomic<int> lateRuns{0};
        std::thread poster([&] {
            while (!stop) {
                if (gate.post([&] { if (ownerGone) ++lateRuns; })) ++accepted;
                std::this_thread::yield();
            }
        });
        QTRY_VERIFY(accepted > 10);
        gate.detach();
        owner.reset();
        ownerGone = true;
        QTest::qWait(50);
        stop = true;
        poster.join();
        QCOMPARE(lateRuns.load(), 0);
    }
};

QTEST_GUILESS_MAIN(MacOwnerGateTest)
#include "MacOwnerGateTest.moc"
