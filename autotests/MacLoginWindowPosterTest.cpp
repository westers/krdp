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
enum class Mode { Ack, Nack, Hang, HangIgnoringTerm, DieAfterFirstFrame };

/** The child of a fake helper. Only async-signal-safe calls after fork. Every frame it reads is copied to \a record. */
[[noreturn]] void fakeHelper(int fd, int record, Mode mode)
{
    ::signal(SIGTERM, mode == Mode::HangIgnoringTerm ? SIG_IGN : SIG_DFL); // QtTest installs a handler that runs gdb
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
        QCOMPARE(rig.consoleReads, 3); // clock never moved: a cached answer would be 1
    }

    void pointerMovesMayUseAReadNoOlderThan100Ms()
    {
        Rig rig;
        rig.build();
        PlannedEvent move;
        move.kind = PlannedEvent::Kind::MouseMove;
        move.point = QPointF(10, 20);
        rig.poster->post(move);
        rig.now += 50;
        rig.poster->post(move);
        QCOMPARE(rig.consoleReads, 1);
        rig.now += 60; // 110 ms since the read
        rig.poster->post(move);
        QCOMPARE(rig.consoleReads, 2);
    }

    void aRefusedPostThenAConsoleThatMovedStartsNoSecondHelper()
    {
        Rig rig;
        rig.modes = {Mode::Nack, Mode::Ack};
        rig.build();
        // The first (fresh) read says login window; by the time the helper answers "not privileged" the console is a user's.
        rig.onRead = [&rig] {
            if (rig.consoleReads >= 2) rig.onConsole = false;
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
