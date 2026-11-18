// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

// AUD-C-3: console Fit resize and the physical lease share one output-restore journal.

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

#include "ConsoleResizeSession.h"
#include "ConsoleTopologyLease.h"
#include "OutputRestoreJournal.h"

using namespace KRdp;
using Journal = OutputRestoreJournal;

namespace
{
QByteArray resizeSnapshot(bool resized)
{
    return QStringLiteral(R"({"outputs":[{"name":"DP-3","connected":true,"enabled":true,"currentModeId":"%1","scale":1,"modes":[
        {"id":"1","refreshRate":60,"size":{"width":1920,"height":1080}},
        {"id":"2","refreshRate":60,"size":{"width":1280,"height":720}}]}]})")
        .arg(resized ? 2 : 1)
        .toUtf8();
}
}

class ConsoleOutputJournalTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void fitIsJournaledBeforeTheModeChangesAndDroppedWhenRestored()
    {
        QTemporaryDir directory;
        Journal journal(directory.filePath(QStringLiteral("j.json")));
        ConsoleResizeExecutor::Reply pending;
        QStringList args;
        QVector<Journal::Entry> journalAtApply;
        ConsoleResizeSession session(nullptr, [&](auto arguments, auto reply) {
            args = arguments;
            if (arguments.first().startsWith(QStringLiteral("output."))) journalAtApply = journal.entries();
            pending = reply;
        });
        session.setJournal(&journal, QStringLiteral("3"));
        session.setControl({1, true});
        session.request({11, 1, QStringLiteral("DP-3"), QSize(1280, 720), 1});
        std::exchange(pending, {})(true, resizeSnapshot(false)); // Discovery.
        QCOMPARE(args.first(), QStringLiteral("output.DP-3.mode.2"));
        // Written before kscreen-doctor ran the mode change.
        QCOMPARE(journalAtApply.size(), 1);
        const auto entry = journalAtApply.first();
        QCOMPARE(entry.owner, QString::fromLatin1(Journal::ConsoleResizeOwner));
        QCOMPARE(entry.pid, qint64(getpid()));
        QCOMPARE(entry.outputs.size(), 1);
        QCOMPARE(entry.outputs.first().original.mode, QStringLiteral("1"));
        QCOMPARE(entry.outputs.first().applied.mode, QStringLiteral("2"));
        std::exchange(pending, {})(true, {});
        std::exchange(pending, {})(true, resizeSnapshot(true)); // Verified apply.
        QCOMPARE(journal.entries().size(), 1); // Still owed while the Fit is in place.

        // A crash now would leave the entry for the next worker. Instead the
        // controller leaves: the session restores and releases it.
        session.setControl({2, false});
        std::exchange(pending, {})(true, resizeSnapshot(true));
        QCOMPARE(args.first(), QStringLiteral("output.DP-3.mode.1"));
        std::exchange(pending, {})(true, {});
        std::exchange(pending, {})(true, resizeSnapshot(false));
        QVERIFY(journal.entries().isEmpty());
        QVERIFY(!QFile::exists(journal.path()));
    }

    void failedRestoreKeepsTheEntry()
    {
        QTemporaryDir directory;
        Journal journal(directory.filePath(QStringLiteral("j.json")));
        ConsoleResizeExecutor::Reply pending;
        ConsoleResizeSession session(nullptr, [&](auto, auto reply) { pending = reply; });
        session.setJournal(&journal, QStringLiteral("3"));
        session.setControl({1, true});
        session.request({11, 1, QStringLiteral("DP-3"), QSize(1280, 720), 1});
        std::exchange(pending, {})(true, resizeSnapshot(false));
        std::exchange(pending, {})(true, {});
        std::exchange(pending, {})(true, resizeSnapshot(true));
        session.stop();
        std::exchange(pending, {})(false, {}); // Cannot even read the outputs.
        QCOMPARE(journal.entries().size(), 1); // Left for the next worker's replay.
    }

    void leaseJournalsOnlyChangedFields()
    {
        ConsoleTopologyLease::State lease;
        ConsoleTopologyPlan::OutputState dp{QStringLiteral("DP-1"), QPoint(0, 0), 1.5, {QStringLiteral("1"), QSize(2560, 1440), 60000}, {}};
        ConsoleTopologyPlan::OutputState hdmi{QStringLiteral("HDMI-A-1"), QPoint(1707, 0), 1.0, {QStringLiteral("3"), QSize(1920, 1080), 60000}, {}};
        lease.original.states = {{dp.name, dp}, {hdmi.name, hdmi}};
        lease.original.priorities = {{dp.name, 1}, {hdmi.name, 2}};
        lease.cumulative.afterPriorities = {{dp.name, 2}, {hdmi.name, 1}};
        lease.cumulative.modes.insert(dp.name, {QSize(1920, 1080), 1.0});
        lease.selected.insert(dp.name, {QStringLiteral("5"), QSize(1920, 1080), 60000});
        lease.cumulative.positions.insert(hdmi.name, QPoint(-1920, 0));
        const auto outputs = ConsoleTopologyLease::journalOutputs(lease);
        QCOMPARE(outputs.size(), 2);
        const auto &first = outputs[0].name == dp.name ? outputs[0] : outputs[1];
        const auto &second = outputs[0].name == dp.name ? outputs[1] : outputs[0];
        QCOMPARE(first.original.mode, QStringLiteral("1"));
        QCOMPARE(first.applied.mode, QStringLiteral("5"));
        QCOMPARE(first.original.scale, std::optional<double>(1.5));
        QCOMPARE(first.applied.scale, std::optional<double>(1.0));
        QCOMPARE(first.original.priority, std::optional<int>(1));
        QCOMPARE(first.applied.priority, std::optional<int>(2));
        QVERIFY(!first.original.position);
        QCOMPARE(second.original.position, std::optional<QPoint>(QPoint(1707, 0)));
        QCOMPARE(second.applied.position, std::optional<QPoint>(QPoint(-1920, 0)));
        QVERIFY(second.original.mode.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ConsoleOutputJournalTest)

#include "ConsoleOutputJournalTest.moc"
