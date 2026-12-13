// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The login-window input poster on the worker side, against FAKE helper processes (forked children that read frames and answer, hang,
// die or refuse) and a fake console. Nothing here posts a real event.
#include <QTest>

#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <QElapsedTimer>

#include <cerrno>
#include <memory>
#include <vector>

#include "LoginWindowInputPoster.h"

using namespace KRdp;
using namespace KRdp::LoginWindowInput;

namespace
{
enum class Mode { Ack, Nack, Hang, HangIgnoringTerm, DieAfterFirstFrame, SlowStart, NoReady, WrongByte };

/** The child of a fake helper. Only async-signal-safe calls after fork. Every frame it reads is copied to \a record. */
[[noreturn]] void fakeHelper(int fd, int record, Mode mode)
{
    ::signal(SIGTERM, mode == Mode::HangIgnoringTerm ? SIG_IGN : SIG_DFL); // QtTest installs a handler that runs gdb
    if (mode == Mode::NoReady) for (;;) ::pause();
    if (mode == Mode::WrongByte) {
        const quint8 wrong = AckByte;
        [[maybe_unused]] const ssize_t w = ::write(fd, &wrong, 1);
        for (;;) ::pause();
    }
    if (mode == Mode::SlowStart) ::usleep(600 * 1000);
    {
        const quint8 ready = ReadyByte;
        [[maybe_unused]] const ssize_t r = ::write(fd, &ready, 1);
    }
    for (;;) {
        char buffer[FrameSize];
        int have = 0;
        while (have < FrameSize) {
            const ssize_t got = ::read(fd, buffer + have, size_t(FrameSize - have));
            if (got <= 0) _exit(ExitParentGone);
            have += int(got);
        }
        [[maybe_unused]] const ssize_t copied = ::write(record, buffer, FrameSize);
        const quint8 ack = AckByte;
        const quint8 nack = NackByte;
        switch (mode) {
        case Mode::SlowStart:
        case Mode::NoReady:
        case Mode::WrongByte:
        case Mode::Ack: {
            [[maybe_unused]] const ssize_t a = ::write(fd, &ack, 1);
            break;
        }
        case Mode::Nack: {
            [[maybe_unused]] const ssize_t n = ::write(fd, &nack, 1);
            _exit(ExitConsoleChanged);
        }
        case Mode::Hang:
        case Mode::HangIgnoringTerm:
            for (;;) ::pause();
        case Mode::DieAfterFirstFrame:
            _exit(1);
        }
    }
}

PlannedEvent plannedKey(quint16 code, bool down)
{
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Key;
    event.keyCode = code;
    event.down = down;
    return event;
}

bool processIsGone(pid_t pid)
{
    return ::kill(pid, 0) != 0 && errno == ESRCH; // a zombie still answers kill(pid, 0) with success
}

ConsoleView loginWindowView()
{
    ConsoleView view;
    view.storeReadable = true;
    view.scName = QString();
    view.scUid = 0;
    ConsoleSessionEntry entry;
    entry.onConsole = true;
    entry.loginDone = false;
    entry.uid = 88;
    entry.gid = 88;
    view.session = entry;
    view.windowServerUid = 88;
    return view;
}

ConsoleView userView()
{
    ConsoleView view = loginWindowView();
    view.scName = QStringLiteral("someone");
    view.scUid = 501;
    view.session->loginDone = true;
    view.session->uid = 501;
    view.session->gid = 20;
    return view;
}

/** A rig: fake helpers by queue (the last mode repeats), a fake console, a fake clock, recorded logs and received frames. */
struct Rig {
    std::vector<Mode> modes;
    int spawns = 0;
    std::vector<pid_t> pids;
    std::vector<int> recordReaders; ///< per spawned helper
    bool onConsole = true;
    int consoleReads = 0;
    std::function<void()> onRead; ///< runs inside every console read (the console moves between two posts)
    qint64 now = 1000;
    QStringList logs;
    QStringList errors; ///< the error lines (the failure streak)
    int failSpawns = 0; ///< the next this many spawns fail outright
    std::vector<int> sleeps;
    HelperTimings timings;
    std::unique_ptr<LoginWindowInputPoster> poster;

    Rig()
    {
        timings.ackMs = 400;
        timings.termWaitMs = 100;
        timings.killWaitMs = 2000;
    }
    ~Rig()
    {
        poster.reset();
        for (const int fd : recordReaders) ::close(fd);
    }

    void build()
    {
        PosterDeps deps;
        deps.spawn = [this]() -> std::optional<SpawnedHelper> {
            if (failSpawns > 0) {
                --failSpawns;
                ++spawns;
                return std::nullopt;
            }
            const Mode mode = modes.empty() ? Mode::Ack : modes[size_t(std::min<int>(spawns, int(modes.size()) - 1))];
            ++spawns;
            int pair[2];
            int record[2];
            if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0 || ::pipe(record) != 0) return std::nullopt;
            const pid_t pid = ::fork();
            if (pid == 0) {
                ::close(pair[0]);
                ::close(record[0]);
                fakeHelper(pair[1], record[1], mode);
            }
            ::close(pair[1]);
            ::close(record[1]);
            ::fcntl(pair[0], F_SETFL, ::fcntl(pair[0], F_GETFL) | O_NONBLOCK);
            ::fcntl(record[0], F_SETFL, ::fcntl(record[0], F_GETFL) | O_NONBLOCK);
            pids.push_back(pid);
            recordReaders.push_back(record[0]);
            return SpawnedHelper{pid, pair[0]};
        };
        deps.readConsole = [this] {
            ++consoleReads;
            if (onRead) onRead();
            return onConsole ? loginWindowView() : userView();
        };
        deps.nowMs = [this] { return now; };
        deps.log = [this](const QString &line) { logs << line; };
        deps.logError = [this](const QString &line) { errors << line; };
        deps.sleepMs = [this](int ms) { sleeps.push_back(ms); };
        deps.timings = timings;
        poster = std::make_unique<LoginWindowInputPoster>(std::move(deps));
    }

    /** Every frame helper \a index has received so far. */
    std::vector<Message> received(int index)
    {
        std::vector<Message> out;
        QByteArray all;
        char chunk[256];
        for (;;) {
            const ssize_t got = ::read(recordReaders[size_t(index)], chunk, sizeof chunk);
            if (got <= 0) break;
            all.append(chunk, int(got));
        }
        for (int at = 0; at + FrameSize <= all.size(); at += FrameSize) {
            if (const auto message = decode(all.mid(at, FrameSize))) out.push_back(*message);
        }
        return out;
    }

    int reapedCount() const
    {
        int gone = 0;
        for (const pid_t pid : pids) gone += processIsGone(pid) ? 1 : 0;
        return gone;
    }
};
}

class MacLoginWindowPosterTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void typedEventsReachTheHelperInOrderAndTheFramesAreAnswered()
    {
        Rig rig;
        rig.build();
        rig.poster->post(plannedKey(12, true));
        rig.poster->post(plannedKey(12, false));
        QCOMPARE(rig.spawns, 1);
        const auto frames = rig.received(0);
        QCOMPARE(int(frames.size()), 2);
        QVERIFY(frames[0].down);
        QVERIFY(!frames[1].down);
        QCOMPARE(frames[1].keyCode, quint16(12));
    }

    void thePauseAfterATapIsKept()
    {
        Rig rig;
        rig.build();
        PlannedEvent event = plannedKey(12, true);
        event.pauseAfterMs = 7;
        rig.poster->post(event);
        QCOMPARE(int(rig.sleeps.size()), 1);
        QCOMPARE(rig.sleeps[0], 7);
    }

    // ---- Review Focus 3: nothing goes to a user's desktop ----

    void theConsoleMovesToAUserBetweenTwoPostsAndNothingMoreIsPosted()
    {
        Rig rig;
        rig.build();
        rig.poster->post(plannedKey(12, true));
        QCOMPARE(int(rig.received(0).size()), 1);
        const pid_t helperPid = rig.pids[0];
        rig.onConsole = false; // sign-in: the console is the user's now
        rig.now += 20; // well inside the 100 ms a cached answer could live
        rig.poster->post(plannedKey(13, true));
        rig.poster->post(plannedKey(13, false));
        rig.poster->post(plannedKey(12, false)); // the release of the held key goes nowhere either
        QCOMPARE(int(rig.received(0).size()), 0); // nothing after the first frame
        QCOMPARE(rig.spawns, 1);
        QVERIFY(processIsGone(helperPid)); // the helper was killed and reaped, no zombie
    }

    void typedEventsReadTheConsoleUncachedEvenWithinTheCacheWindow()
    {
        Rig rig;
        rig.build();
        rig.poster->post(plannedKey(1, true));
        rig.poster->post(plannedKey(1, false));
        rig.poster->post(plannedKey(2, true));
        QCOMPARE(rig.consoleReads, 4); // clock never moved: a cached answer would be 1. The first event reads twice (the post, then the helper start)
    }

    void pointerMovesMayUseAReadNoOlderThan100Ms()
    {
        Rig rig;
        rig.build();
        PlannedEvent move;
        move.kind = PlannedEvent::Kind::MouseMove;
        move.point = QPointF(10, 20);
        rig.poster->post(move); // reads for the post and, uncached, before the helper starts
        QCOMPARE(rig.consoleReads, 2);
        rig.now += 50;
        rig.poster->post(move);
        QCOMPARE(rig.consoleReads, 2); // 50 ms old: cached
        rig.now += 60; // 110 ms since the read
        rig.poster->post(move);
        QCOMPARE(rig.consoleReads, 3);
    }

    void aRefusedPostThenAConsoleThatMovedStartsNoSecondHelper()
    {
        Rig rig;
        rig.modes = {Mode::Nack, Mode::Ack};
        rig.build();
        // The first (fresh) read says login window; by the time the helper answers "not privileged" the console is a user's.
        rig.onRead = [&rig] {
            if (rig.consoleReads >= 3) rig.onConsole = false; // read 1: the post, 2: before the helper starts, 3: before the retry
        };
        rig.poster->post(plannedKey(12, true));
        QCOMPARE(rig.spawns, 1); // no helper was started as the new console uid
        QVERIFY(processIsGone(rig.pids[0]));
        rig.now += 6000; // even long after, with the console still a user's
        rig.poster->post(plannedKey(13, true));
        QCOMPARE(rig.spawns, 1);
        QVERIFY(rig.logs.join(QLatin1Char('\n')).contains(QStringLiteral("no longer on the console")));
    }

    void aRefusedPostWithTheLoginWindowStillThereIsRetriedOnceWithAFreshHelper()
    {
        Rig rig;
        rig.modes = {Mode::Nack, Mode::Ack};
        rig.build();
        rig.poster->post(plannedKey(12, true));
        QCOMPARE(rig.spawns, 2);
        QCOMPARE(int(rig.received(0).size()), 1); // the refused one
        const auto second = rig.received(1);
        QCOMPARE(int(second.size()), 1); // the same event, once
        QCOMPARE(second[0].keyCode, quint16(12));
        QVERIFY(second[0].down);
        QVERIFY(processIsGone(rig.pids[0]));
    }

    void aKernelThatKeepsRefusingStartsAtMostOneExtraHelperEveryFiveSeconds()
    {
        Rig rig;
        rig.modes = {Mode::Nack};
        rig.build();
        rig.poster->post(plannedKey(1, true));
        QCOMPARE(rig.spawns, 2);
        rig.now += 100;
        rig.poster->post(plannedKey(1, false));
        rig.poster->post(plannedKey(2, true));
        QCOMPARE(rig.spawns, 2); // inside the limit: nothing started
        rig.now += 5000;
        rig.poster->post(plannedKey(3, true));
        QCOMPARE(rig.spawns, 4);
        for (const pid_t pid : rig.pids) QVERIFY(processIsGone(pid));
    }

    // ---- final fix wave, B4/B5/B6 ----

    void aFlappingHelperWaitsFiveThenTenThenThirtySecondsAndOneAckResetsIt()
    {
        Rig rig;
        rig.failSpawns = 100;
        rig.build();
        rig.poster->post(plannedKey(1, true)); // failure 1: the next start needs 5 s
        QCOMPARE(rig.spawns, 1);
        rig.now += 4900;
        rig.poster->post(plannedKey(1, false));
        QCOMPARE(rig.spawns, 1);
        rig.now += 100;
        rig.poster->post(plannedKey(2, true)); // failure 2: the next start needs 10 s
        QCOMPARE(rig.spawns, 2);
        rig.now += 9900;
        rig.poster->post(plannedKey(2, false));
        QCOMPARE(rig.spawns, 2);
        rig.now += 100;
        rig.poster->post(plannedKey(3, true)); // failure 3: 30 s from now on
        QCOMPARE(rig.spawns, 3);
        rig.now += 29900;
        rig.poster->post(plannedKey(3, false));
        QCOMPARE(rig.spawns, 3);
        rig.now += 100;
        rig.poster->post(plannedKey(4, true)); // failure 4: still 30 s
        QCOMPARE(rig.spawns, 4);
        rig.now += 29900;
        rig.poster->post(plannedKey(4, false));
        QCOMPARE(rig.spawns, 4);
        rig.now += 100;
        rig.failSpawns = 0; // the helper works now
        rig.poster->post(plannedKey(5, true));
        QCOMPARE(rig.spawns, 5);
        QCOMPARE(int(rig.received(0).size()), 1);
        QVERIFY(rig.errors.size() == 1); // one error line for the whole streak of four
    }

    void theBackoffIsFiveSecondsAgainAfterAnAcknowledgedPost()
    {
        Rig rig;
        rig.modes = {Mode::DieAfterFirstFrame, Mode::Ack};
        rig.build();
        rig.poster->post(plannedKey(1, true)); // helper 1 dies after the frame: Lost
        QCOMPARE(rig.spawns, 1);
        rig.now += 5000;
        rig.poster->post(plannedKey(2, true)); // helper 2 answers: the back-off resets
        QCOMPARE(rig.spawns, 2);
        QVERIFY(rig.errors.isEmpty());
    }

    void threeFailedStartsInARowLogOneErrorLineWithTheCauseAndRecoveryOneLine()
    {
        Rig rig;
        rig.failSpawns = 3;
        rig.build();
        for (const qint64 wait : {0, 5000, 10000}) {
            rig.now += wait;
            rig.poster->post(plannedKey(1, true));
        }
        QCOMPARE(rig.spawns, 3);
        QCOMPARE(int(rig.errors.size()), 1);
        QVERIFY2(rig.errors[0].contains(QStringLiteral("3 times")) && rig.errors[0].contains(QStringLiteral("spawned")), qPrintable(rig.errors[0]));
        rig.now += 30000;
        rig.poster->post(plannedKey(1, true)); // works again
        QCOMPARE(rig.spawns, 4);
        QCOMPARE(int(rig.errors.size()), 1); // no second error line
        int recovery = 0;
        for (const QString &line : rig.logs) recovery += line.contains(QStringLiteral("works again")) ? 1 : 0;
        QCOMPARE(recovery, 1);
        for (const QString &line : rig.logs + rig.errors) QVERIFY(!line.contains(QStringLiteral("keyCode"))); // no content
    }

    void aHelperThatKeepsExitingWithAStatusIsReportedWithThatStatus()
    {
        Rig rig;
        rig.modes = {Mode::NoReady}; // never ready: killed after the start limit
        rig.timings.startMs = 100;
        rig.build();
        for (const qint64 wait : {0, 5000, 10000}) {
            rig.now += wait;
            rig.poster->post(plannedKey(1, true));
        }
        QCOMPARE(int(rig.errors.size()), 1);
        QVERIFY2(rig.errors[0].contains(QStringLiteral("no ready answer")), qPrintable(rig.errors[0]));
        for (const pid_t pid : rig.pids) QVERIFY(processIsGone(pid));
    }

    void aWriteToADeadHelperIsLostNotAFatalSigpipe()
    {
        struct sigaction fatal{};
        fatal.sa_handler = SIG_DFL;
        sigemptyset(&fatal.sa_mask);
        struct sigaction previous{};
        ::sigaction(SIGPIPE, &fatal, &previous);
        HelperProcess helper(
            [] () -> std::optional<SpawnedHelper> {
                int pair[2];
                if (::socketpair(AF_UNIX, SOCK_STREAM, 0, pair) != 0) return std::nullopt;
                const pid_t pid = ::fork();
                if (pid == 0) {
                    ::close(pair[0]);
                    const quint8 ready = ReadyByte;
                    [[maybe_unused]] const ssize_t w = ::write(pair[1], &ready, 1);
                    _exit(3); // ready, then gone
                }
                ::close(pair[1]);
                ::fcntl(pair[0], F_SETFL, ::fcntl(pair[0], F_GETFL) | O_NONBLOCK);
                return SpawnedHelper{pid, pair[0]};
            },
            [](const QString &) {});
        QVERIFY(helper.start());
        int status = 0;
        ::waitpid(helper.pid(), &status, 0); // the child is gone and its end of the socket is closed
        QVERIFY(helper.sendAndWait(Message{}) == Reply::Lost); // under the default SIGPIPE action a plain send() would end this process here
        ::sigaction(SIGPIPE, &previous, nullptr);
        helper.stop(HelperProcess::How::Kill);
    }

    // ---- Review Focus 2: a helper that dies, hangs or is replaced leaves nothing held ----

    void aHelperThatHangsOnAnEventIsKilledWithinTheWatchdogAndReapedAndTheNextOneReleasesIt()
    {
        Rig rig;
        rig.modes = {Mode::Hang, Mode::Ack};
        rig.build();
        QElapsedTimer timer;
        timer.start();
        rig.poster->post(plannedKey(30, true)); // no answer: lost after 400 ms
        QVERIFY2(timer.elapsed() >= 350 && timer.elapsed() < 2500, qPrintable(QString::number(timer.elapsed())));
        QVERIFY(processIsGone(rig.pids[0])); // SIGKILL and reaped, no zombie
        rig.now += 1000; // inside 5 s: no new helper, the event is dropped
        rig.poster->post(plannedKey(31, true));
        QCOMPARE(rig.spawns, 1);
        rig.now += 5000;
        rig.poster->post(plannedKey(32, true)); // the new helper releases 30 (it may have been posted) first
        QCOMPARE(rig.spawns, 2);
        const auto frames = rig.received(1);
        QCOMPARE(int(frames.size()), 2);
        QCOMPARE(frames[0].keyCode, quint16(30));
        QVERIFY(!frames[0].down);
        QCOMPARE(frames[1].keyCode, quint16(32));
        QVERIFY(frames[1].down);
    }

    void aHelperThatHangsOnARelease_KeepsThemHeldForTheNextOne()
    {
        Rig rig;
        rig.modes = {Mode::Ack, Mode::Hang, Mode::Ack};
        rig.build();
        rig.poster->post(plannedKey(30, true)); // helper 0: acknowledged, held
        rig.poster->post(plannedKey(31, true));
        ::kill(rig.pids[0], SIGKILL); // a crash
        ::usleep(50 * 1000);
        rig.now += 6000;
        rig.poster->post(plannedKey(32, true)); // helper 1 hangs on the first release: killed, this event is dropped
        QCOMPARE(rig.spawns, 2);
        QVERIFY(processIsGone(rig.pids[1]));
        rig.now += 1000;
        rig.poster->post(plannedKey(33, true)); // inside 5 s
        QCOMPARE(rig.spawns, 2);
        rig.now += 5000;
        rig.poster->post(plannedKey(34, true)); // helper 2: both releases, newest first, then the event
        QCOMPARE(rig.spawns, 3);
        const auto frames = rig.received(2);
        QCOMPARE(int(frames.size()), 3);
        QCOMPARE(frames[0].keyCode, quint16(31));
        QCOMPARE(frames[1].keyCode, quint16(30));
        QVERIFY(!frames[0].down && !frames[1].down);
        QCOMPARE(frames[2].keyCode, quint16(34));
        QVERIFY(frames[2].down);
        QVERIFY(processIsGone(rig.pids[0]));
    }

    void aHelperThatDiesMidSessionIsReplacedAndItsHeldKeysAreReleased()
    {
        Rig rig;
        rig.modes = {Mode::DieAfterFirstFrame, Mode::Ack};
        rig.build();
        rig.poster->post(plannedKey(40, true)); // the helper dies without answering: lost, maybe delivered
        QCOMPARE(rig.spawns, 1);
        QVERIFY(processIsGone(rig.pids[0]));
        rig.now += 6000;
        rig.poster->post(plannedKey(41, true));
        QCOMPARE(rig.spawns, 2);
        const auto frames = rig.received(1);
        QCOMPARE(int(frames.size()), 2);
        QCOMPARE(frames[0].keyCode, quint16(40));
        QVERIFY(!frames[0].down);
        QCOMPARE(frames[1].keyCode, quint16(41));
    }

    void aHelperKilledFromOutsideIsNoticedAndNothingStaysDown()
    {
        Rig rig;
        rig.build();
        rig.poster->post(plannedKey(50, true));
        ::kill(rig.pids[0], SIGKILL);
        ::usleep(50 * 1000);
        rig.now += 6000;
        rig.poster->post(plannedKey(51, true));
        QCOMPARE(rig.spawns, 2);
        const auto frames = rig.received(1);
        QCOMPARE(int(frames.size()), 2);
        QCOMPARE(frames[0].keyCode, quint16(50));
        QVERIFY(!frames[0].down);
        QVERIFY(processIsGone(rig.pids[0]));
    }

    void whenTheLoginWindowLeftWhileAHelperWasDownNothingIsReleasedIntoTheUsersSession()
    {
        Rig rig;
        rig.modes = {Mode::Ack, Mode::Ack};
        rig.build();
        rig.poster->post(plannedKey(60, true));
        ::kill(rig.pids[0], SIGKILL);
        ::usleep(50 * 1000);
        rig.onConsole = false;
        rig.now += 6000;
        rig.poster->post(plannedKey(61, true));
        QCOMPARE(rig.spawns, 1); // no second helper: the console is a user's
        rig.onConsole = true; // the login window is back
        rig.now += 6000;
        rig.poster->post(plannedKey(62, true));
        QCOMPARE(rig.spawns, 2);
        const auto frames = rig.received(1);
        QCOMPARE(int(frames.size()), 1); // the held 60 was forgotten, not released
        QCOMPARE(frames[0].keyCode, quint16(62));
    }

    void theWorkerEndingStopsTheHelperAndLeavesNoZombie()
    {
        pid_t pid = 0;
        {
            Rig rig;
            rig.build();
            rig.poster->post(plannedKey(70, true));
            pid = rig.pids[0];
            QVERIFY(!processIsGone(pid));
            rig.poster.reset(); // the worker ends
            QVERIFY(processIsGone(pid));
        }
        int status = 0;
        QCOMPARE(::waitpid(pid, &status, WNOHANG), pid_t(-1)); // nothing left to reap
        QCOMPARE(errno, ECHILD);
    }

    void aHelperThatIgnoresSigtermIsKilledWhenTheWorkerEnds()
    {
        Rig rig;
        rig.modes = {Mode::HangIgnoringTerm};
        rig.timings.ackMs = 50;
        rig.build();
        rig.poster->post(plannedKey(71, true)); // hung: killed at once, not politely
        QVERIFY(processIsGone(rig.pids[0]));
    }

    void aProcessThatCannotBeReapedIsRememberedAndReapedLater()
    {
        bool blocked = true;
        pid_t victim = 0;
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        HelperTimings timings;
        timings.termWaitMs = 20;
        timings.killWaitMs = 60;
        QStringList log;
        HelperProcess process(
            [&]() -> std::optional<SpawnedHelper> {
                victim = ::fork();
                if (victim == 0) {
                    ::close(pair[0]);
                    const quint8 ready = ReadyByte;
                    [[maybe_unused]] const ssize_t r = ::write(pair[1], &ready, 1);
                    for (;;) ::pause();
                }
                ::close(pair[1]);
                return SpawnedHelper{victim, pair[0]};
            },
            [&log](const QString &line) { log << line; }, timings,
            [&blocked](pid_t pid, int *status, int options) -> pid_t {
                if (blocked) return 0; // "still alive" to the watcher
                return ::waitpid(pid, status, options);
            });
        QVERIFY(process.start());
        process.stop(HelperProcess::How::Kill);
        QCOMPARE(process.abandonedCount(), 1);
        QCOMPARE(process.pid(), pid_t(0));
        blocked = false;
        process.reapAbandoned();
        QCOMPARE(process.abandonedCount(), 0);
        QVERIFY(processIsGone(victim));
    }


    // ---- fix round 1 ----

    void aPointerEventAfterAHelperDiedStartsNoHelperWhenTheConsoleMovedInsideTheCacheWindow()
    {
        Rig rig;
        rig.build();
        PlannedEvent move;
        move.kind = PlannedEvent::Kind::MouseMove;
        move.point = QPointF(5, 6);
        rig.poster->post(move); // t=1000: helper 0 starts
        rig.now = 6990;
        rig.poster->post(move); // the cache is refreshed with a yes at 6990; helper 0 is alive and answers
        ::kill(rig.pids[0], SIGKILL); // it dies
        ::usleep(50 * 1000);
        rig.onConsole = false; // sign-in: the console is the user's
        rig.now = 7000; // the cached yes is 10 ms old and the 5 s restart limit (from t=1000) is over
        rig.poster->post(move);
        QCOMPARE(rig.spawns, 1); // no helper was started as the new console uid
        QVERIFY(processIsGone(rig.pids[0]));
    }

    void aSlowStartInsideTheStartLimitWorksAndThePostWindowStaysShort()
    {
        Rig rig;
        rig.modes = {Mode::SlowStart};
        rig.build();
        QElapsedTimer timer;
        timer.start();
        rig.poster->post(plannedKey(12, true));
        QVERIFY2(timer.elapsed() >= 500, qPrintable(QString::number(timer.elapsed()))); // 600 ms start, longer than the 400 ms post window
        QCOMPARE(int(rig.received(0).size()), 1);
        QVERIFY(!processIsGone(rig.pids[0]));
    }

    void noReadyByteIsAFailedStartAndTheHelperIsKilledAndReaped()
    {
        Rig rig;
        rig.modes = {Mode::NoReady, Mode::Ack};
        rig.timings.startMs = 200;
        rig.build();
        rig.poster->post(plannedKey(12, true));
        QCOMPARE(rig.spawns, 1);
        QVERIFY(processIsGone(rig.pids[0]));
        QVERIFY(rig.logs.join(QLatin1Char('\n')).contains(QStringLiteral("did not become ready")));
        rig.now += 1000; // the restart limit as before
        rig.poster->post(plannedKey(12, false));
        QCOMPARE(rig.spawns, 1);
        rig.now += 5000;
        rig.poster->post(plannedKey(13, true));
        QCOMPARE(rig.spawns, 2);
        QCOMPARE(int(rig.received(1).size()), 1);
    }

    void aHelperThatSendsSomethingOtherThanReadyIsKilled()
    {
        Rig rig;
        rig.modes = {Mode::WrongByte};
        rig.build();
        rig.poster->post(plannedKey(12, true));
        QCOMPARE(rig.spawns, 1);
        QVERIFY(processIsGone(rig.pids[0]));
        QCOMPARE(int(rig.received(0).size()), 0);
    }

    void droppedEventsAreCountedByKindAndTheResumeIsLogged()
    {
        Rig rig;
        rig.modes = {Mode::DieAfterFirstFrame, Mode::Ack};
        rig.build();
        rig.poster->post(plannedKey(40, true)); // lost
        rig.now += 100;
        rig.poster->post(plannedKey(41, true)); // restart limit: dropped
        PlannedEvent click;
        click.kind = PlannedEvent::Kind::MouseButton;
        click.down = true;
        click.point = QPointF(8, 9);
        rig.poster->post(click); // dropped
        rig.now += 6000;
        rig.poster->post(plannedKey(42, true)); // delivery resumes
        const QString all = rig.logs.join(QLatin1Char('\n'));
        QVERIFY2(all.contains(QStringLiteral("not delivered so far: key 1")), qPrintable(all));
        QVERIFY2(all.contains(QStringLiteral("delivery resumed after dropping key 2, button 1")), qPrintable(all));
        for (const char *secret : {"40", "41", "42"}) {
            for (const QString &line : std::as_const(rig.logs)) {
                if (line.contains(QStringLiteral("pid"))) continue;
                QVERIFY2(!line.contains(QLatin1String(secret)), qPrintable(line));
            }
        }
    }

    void theConsoleLeftLineIsLoggedOncePerTransition()
    {
        Rig rig;
        rig.build();
        rig.poster->post(plannedKey(1, true));
        rig.onConsole = false;
        rig.poster->post(plannedKey(2, true));
        rig.poster->post(plannedKey(3, true));
        rig.now += 100;
        rig.poster->post(plannedKey(4, true));
        const auto count = [&rig] {
            int n = 0;
            for (const QString &line : std::as_const(rig.logs)) n += line.contains(QStringLiteral("no longer on the console")) ? 1 : 0;
            return n;
        };
        QCOMPARE(count(), 1);
        rig.onConsole = true;
        rig.now += 100; // everything below happens inside one 5 s log throttle window
        rig.poster->post(plannedKey(5, true));
        rig.onConsole = false;
        rig.now += 10;
        rig.poster->post(plannedKey(6, true));
        QCOMPARE(count(), 2); // a new transition logs again, even inside the general log throttle
    }

    void theHelperGetsAMinimalEnvironmentAndTheDocumentedArguments()
    {
        const auto environment = helperEnvironment();
        QVERIFY(std::find(environment.begin(), environment.end(), "QT_ENABLE_REGEXP_JIT=0") != environment.end());
        QCOMPARE(int(environment.size()), 2);
        for (const std::string &entry : environment) {
            QVERIFY(entry.rfind("HOME=", 0) != 0);
            QVERIFY(entry.rfind("PATH=", 0) == 0 || entry.rfind("QT_ENABLE_REGEXP_JIT=", 0) == 0);
        }
        const auto arguments = helperArguments("/x/farside-worker", 7);
        QCOMPARE(int(arguments.size()), 3);
        QCOMPARE(arguments[1], std::string("--login-window-input-helper"));
        QCOMPARE(arguments[2], std::string("7"));
    }

    // ---- Review Focus 5: no key code, character or position in a log line ----

    void logLinesCarryKindsAndCodesOnly()
    {
        Rig rig;
        rig.modes = {Mode::Nack, Mode::Hang, Mode::Ack};
        rig.timings.ackMs = 100;
        rig.build();
        PlannedEvent typed = plannedKey(48211, true);
        PlannedEvent click;
        click.kind = PlannedEvent::Kind::MouseButton;
        click.down = true;
        click.point = QPointF(31337, 27183);
        PlannedEvent text;
        text.kind = PlannedEvent::Kind::Text;
        text.text = QStringLiteral("hunter2secret");
        PlannedEvent scroll;
        scroll.kind = PlannedEvent::Kind::Scroll;
        scroll.scrollY = 93517;
        rig.poster->post(typed);
        rig.now += 6000;
        rig.poster->post(click);
        rig.now += 6000;
        rig.poster->post(text);
        rig.now += 6000;
        rig.poster->post(scroll);
        rig.onConsole = false;
        rig.now += 6000;
        rig.poster->post(typed);
        QVERIFY(!rig.logs.isEmpty());
        for (const QString &line : std::as_const(rig.logs)) {
            for (const char *secret : {"48211", "31337", "27183", "93517", "hunter2", "0xbc93"}) {
                QVERIFY2(!line.contains(QLatin1String(secret)), qPrintable(line));
            }
        }
        // The kind of the unsupported event is named.
        QVERIFY(rig.logs.join(QLatin1Char('\n')).contains(QStringLiteral("kind 1")));
    }
};

QTEST_GUILESS_MAIN(MacLoginWindowPosterTest)
#include "MacLoginWindowPosterTest.moc"
