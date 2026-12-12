// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include <QTest>

#include "ConsoleHandoff.h"

using namespace KRdp;

namespace
{
ConsoleSeat::Session greeter()
{
    return {QStringLiteral("1"), QStringLiteral("sddm"), QStringLiteral("seat0"), QStringLiteral("wayland"), QStringLiteral("greeter"), QStringLiteral("active"), true, 107};
}

ConsoleSeat::Session user()
{
    return {QStringLiteral("3"), QStringLiteral("westers"), QStringLiteral("seat0"), QStringLiteral("wayland"), QStringLiteral("user"), QStringLiteral("active"), true, 1000};
}

ConsoleSeat::Session loginWindow()
{
    ConsoleSeat::Session session{QStringLiteral("console-loginwindow"), QStringLiteral("loginwindow"), QStringLiteral("seat0"), QStringLiteral("wayland"),
                                 QStringLiteral("user"), QStringLiteral("active"), true, 0};
    session.loginWindow = true;
    return session;
}
}

class ConsoleHandoffTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void waitsForWorkerBeforeGrantingInput();
    void revokesGreeterBeforeStartingUser();
    void startsUserWhenGreeterStoppedBeforeSeatPoll();
    void retriesUnchangedTargetAfterWorkerStops();
    void ignoresAStaleWorkerReady();
    void logoutWaitsForOldWorkerAcrossSeatGap();
    void loginWindowTargetIsValidOnlyForRootAndItsOwnId();
    void linuxTargetsWithUidZeroStayInvalid();
    void theLoginWindowAndAUserTakeTurns();
};

void ConsoleHandoffTest::logoutWaitsForOldWorkerAcrossSeatGap()
{
    ConsoleHandoff::State state;
    const auto oldTarget = ConsoleHandoff::targetFor({user()});
    const auto newTarget = ConsoleHandoff::targetFor({greeter()});
    state.select(oldTarget);
    state.workerReady(oldTarget);
    QVERIFY(state.select({}).stopWorker);
    QVERIFY(state.select(newTarget).empty());
    QVERIFY(!state.inputEnabled());
    const auto start = state.workerStopped();
    QVERIFY(start.startWorker);
    QCOMPARE(start.target, newTarget);
    QVERIFY(state.workerReady(newTarget).grantInput);
}

void ConsoleHandoffTest::waitsForWorkerBeforeGrantingInput()
{
    ConsoleHandoff::State state;
    const ConsoleHandoff::Target target = ConsoleHandoff::targetFor({greeter()});
    const auto start = state.select(target);
    QVERIFY(start.startWorker);
    QCOMPARE(start.target, target);
    QVERIFY(!state.inputEnabled());

    const auto ready = state.workerReady(target);
    QVERIFY(ready.grantInput);
    QVERIFY(ready.resetGraphics);
    QVERIFY(ready.requestKeyFrame);
    QCOMPARE(state.activeTarget(), target);
    QVERIFY(state.inputEnabled());
}

void ConsoleHandoffTest::revokesGreeterBeforeStartingUser()
{
    ConsoleHandoff::State state;
    const ConsoleHandoff::Target oldTarget = ConsoleHandoff::targetFor({greeter()});
    const ConsoleHandoff::Target newTarget = ConsoleHandoff::targetFor({greeter(), user()});
    state.select(oldTarget);
    state.workerReady(oldTarget);

    const auto revoke = state.select(newTarget);
    QVERIFY(revoke.revokeInput);
    QVERIFY(revoke.stopWorker);
    QVERIFY(!revoke.startWorker);
    QVERIFY(!state.inputEnabled());

    const auto start = state.workerStopped();
    QVERIFY(start.startWorker);
    QCOMPARE(start.target, newTarget);
    const auto ready = state.workerReady(newTarget);
    QVERIFY(ready.grantInput);
    QVERIFY(ready.resetGraphics);
    QVERIFY(ready.requestKeyFrame);
}

void ConsoleHandoffTest::retriesUnchangedTargetAfterWorkerStops()
{
    ConsoleHandoff::State state;
    const ConsoleHandoff::Target target = ConsoleHandoff::targetFor({greeter()});
    state.select(target);
    state.workerReady(target);

    QVERIFY(state.workerStopped().empty());
    const auto retry = state.select(target);
    QVERIFY(retry.startWorker);
    QCOMPARE(retry.target, target);
}

void ConsoleHandoffTest::startsUserWhenGreeterStoppedBeforeSeatPoll()
{
    ConsoleHandoff::State state;
    const ConsoleHandoff::Target oldTarget = ConsoleHandoff::targetFor({greeter()});
    const ConsoleHandoff::Target newTarget = ConsoleHandoff::targetFor({user()});
    state.select(oldTarget);
    state.workerReady(oldTarget);

    // This is the real SDDM teardown ordering: the greeter socket closes
    // before logind has reported the new active user session.
    QVERIFY(state.workerStopped().empty());
    QVERIFY(!state.inputEnabled());
    const auto start = state.select(newTarget);
    QVERIFY(start.startWorker);
    QCOMPARE(start.target, newTarget);
}

void ConsoleHandoffTest::ignoresAStaleWorkerReady()
{
    ConsoleHandoff::State state;
    const ConsoleHandoff::Target oldTarget = ConsoleHandoff::targetFor({greeter()});
    const ConsoleHandoff::Target newTarget = ConsoleHandoff::targetFor({user()});
    state.select(oldTarget);
    state.select(newTarget);
    state.workerStopped();

    QVERIFY(state.workerReady(oldTarget).empty());
    QVERIFY(!state.inputEnabled());
    QVERIFY(state.workerReady(newTarget).grantInput);
}

void ConsoleHandoffTest::loginWindowTargetIsValidOnlyForRootAndItsOwnId()
{
    const auto target = ConsoleHandoff::targetFor({loginWindow()});
    QVERIFY(target.valid());
    QCOMPARE(target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
    QCOMPARE(target.uid, 0u);
    auto wrongId = target;
    wrongId.sessionId = QStringLiteral("console-0");
    QVERIFY(!wrongId.valid());
    auto asUser = target;
    asUser.kind = ConsoleHandoff::Target::Kind::User;
    QVERIFY(!asUser.valid()); // a user target never runs as root
    auto notRoot = target;
    notRoot.uid = 501;
    QVERIFY(!notRoot.valid()); // the login window is always root
}

void ConsoleHandoffTest::linuxTargetsWithUidZeroStayInvalid()
{
    auto session = user();
    session.uid = 0;
    QVERIFY(!ConsoleHandoff::targetFor({session}).valid());
    QVERIFY(!ConsoleSeat::activeSessionUid({session}, ConsoleSeat::Adapter::PhysicalUser).has_value());
    QVERIFY(ConsoleHandoff::targetFor({user()}).valid());
    QCOMPARE(ConsoleHandoff::targetFor({user()}).kind, ConsoleHandoff::Target::Kind::User);
}

void ConsoleHandoffTest::theLoginWindowAndAUserTakeTurns()
{
    ConsoleHandoff::State state;
    const auto lw = ConsoleHandoff::targetFor({loginWindow()});
    const auto me = ConsoleHandoff::targetFor({user()});
    QVERIFY(state.select(lw).startWorker);
    QVERIFY(state.workerReady(lw).grantInput);
    const auto stop = state.select(me); // sign-in
    QVERIFY(stop.revokeInput);
    QVERIFY(stop.stopWorker);
    QVERIFY(!stop.startWorker);
    QVERIFY(!state.inputEnabled());
    const auto start = state.workerStopped();
    QVERIFY(start.startWorker);
    QCOMPARE(start.target, me);
    const auto ready = state.workerReady(me);
    QVERIFY(ready.grantInput && ready.resetGraphics && ready.requestKeyFrame);
    QVERIFY(state.select(lw).stopWorker); // logout
    const auto back = state.workerStopped();
    QVERIFY(back.startWorker);
    QCOMPARE(back.target, lw);
}

QTEST_GUILESS_MAIN(ConsoleHandoffTest)

#include "ConsoleHandoffTest.moc"
