// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <sys/socket.h>
#include <unistd.h>

#include <csignal>
#include <vector>

#include "LoginWindowInputLoop.h"

using namespace KRdp::LoginWindowInput;

namespace
{
struct FakePort {
    std::vector<Message> posted;
    quint32 result = 0;
    int failAfter = -1; ///< the post number from which `result` is returned, -1 never
    quint32 post(const Message &message, const char **what)
    {
        *what = "key";
        if (failAfter >= 0 && int(posted.size()) >= failAfter) return result;
        posted.push_back(message);
        return 0;
    }
};

Message key(quint16 code, bool down)
{
    Message message;
    message.type = Message::Type::Key;
    message.down = down;
    message.keyCode = code;
    return message;
}

void sendFrame(int fd, const Message &message)
{
    const QByteArray frame = encode(message);
    QCOMPARE(::write(fd, frame.constData(), size_t(frame.size())), ssize_t(frame.size()));
}

volatile sig_atomic_t g_noStop = 0;
}

class MacLoginWindowInputLoopTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void everyFrameIsPostedAndAnswered()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        sendFrame(pair[0], key(0, false));
        ::shutdown(pair[0], SHUT_WR);
        FakePort port;
        QStringList log;
        const int code = runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop);
        QCOMPARE(code, int(ExitParentGone));
        QCOMPARE(int(port.posted.size()), 2);
        quint8 answers[2] = {0, 0};
        QCOMPARE(::read(pair[0], answers, 2), ssize_t(2));
        QCOMPARE(answers[0], AckByte);
        QCOMPARE(answers[1], AckByte);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aRefusedPostIsAnsweredWithANackAndEndsTheHelper()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(4660, true));
        FakePort port;
        port.failAfter = 0;
        port.result = NotPrivileged;
        QStringList log;
        const int code = runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop);
        QCOMPARE(code, int(ExitConsoleChanged));
        QVERIFY(port.posted.empty());
        quint8 answer = 0;
        QCOMPARE(::read(pair[0], &answer, 1), ssize_t(1));
        QCOMPARE(answer, NackByte);
        QVERIFY(!log.isEmpty());
        for (const QString &line : log) {
            QVERIFY2(!line.contains(QStringLiteral("4660")), qPrintable(line)); // no key code in a log line, decimal or hex
            QVERIFY2(!line.contains(QStringLiteral("1234"), Qt::CaseInsensitive), qPrintable(line));
        }
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aRefusedPostOtherThanNotPrivilegedAnswersNackAndKeepsGoing()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        sendFrame(pair[0], key(0, false));
        ::shutdown(pair[0], SHUT_WR);
        FakePort port;
        port.failAfter = 0;
        port.result = 0xe00002bc;
        QStringList log;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop), int(ExitParentGone));
        quint8 answers[2] = {0, 0};
        QCOMPARE(::read(pair[0], answers, 2), ssize_t(2));
        QCOMPARE(answers[0], NackByte);
        QCOMPARE(answers[1], NackByte);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aHelperThatEndsReleasesWhatItPostedDown()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(56, true)); // a modifier
        sendFrame(pair[0], key(0, true)); // a letter
        ::shutdown(pair[0], SHUT_WR); // the worker is gone
        FakePort port;
        QStringList log;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop), int(ExitParentGone));
        QCOMPARE(int(port.posted.size()), 4);
        QCOMPARE(port.posted[2].keyCode, quint16(0)); // newest first
        QVERIFY(!port.posted[2].down);
        QCOMPARE(port.posted[3].keyCode, quint16(56));
        QVERIFY(!port.posted[3].down);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aDownThatTheKernelRefusedIsNeverReleased()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        ::shutdown(pair[0], SHUT_WR);
        FakePort port;
        port.failAfter = 0;
        port.result = 0xe00002bc;
        QStringList log;
        runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop);
        QVERIFY(port.posted.empty()); // not noted as held, so no release either
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aMalformedFrameEndsTheHelperAfterReleasing()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        const QByteArray junk(FrameSize, 'x');
        QCOMPARE(::write(pair[0], junk.constData(), size_t(junk.size())), ssize_t(junk.size()));
        FakePort port;
        QStringList log;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop), int(ExitUsage));
        QCOMPARE(int(port.posted.size()), 2); // the key down and its release
        QVERIFY(!port.posted.back().down);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void aStopSignalAlreadySetEndsTheLoopBeforeItReadsAnything()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(0, true));
        FakePort port;
        QStringList log;
        volatile sig_atomic_t stop = 1;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, stop), int(ExitParentGone));
        QVERIFY(port.posted.empty());
        ::close(pair[0]);
        ::close(pair[1]);
    }

    // ---- defence in depth: the helper asks the console before every post ----

    void theGuardedPortPostsWhileTheLoginWindowIsOnTheConsole()
    {
        FakePort inner;
        bool onConsole = true;
        ConsoleGuardedPort<FakePort, std::function<bool()>> port{inner, [&onConsole] { return onConsole; }};
        const char *what = "";
        QCOMPARE(port.post(key(0, true), &what), quint32(0));
        QCOMPARE(int(inner.posted.size()), 1);
    }

    void theGuardedPortPostsNothingOnceTheConsoleMovedNotEvenReleases()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(7, true)); // posted: the login window is still there
        sendFrame(pair[0], key(8, true)); // the console moved before this one
        ::shutdown(pair[0], SHUT_WR);
        FakePort inner;
        bool onConsole = true;
        int checks = 0;
        auto console = [&onConsole, &checks] {
            if (++checks == 2) onConsole = false; // the check before the second post
            return onConsole;
        };
        ConsoleGuardedPort<FakePort, decltype(console)> port{inner, console};
        QStringList log;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop), int(ExitConsoleChanged));
        QCOMPARE(int(inner.posted.size()), 1); // only the first key: the second was refused and the loop left without releasing
        QVERIFY(inner.posted[0].down);
        quint8 answers[2] = {0, 0};
        QCOMPARE(::read(pair[0], answers, 2), ssize_t(2));
        QCOMPARE(answers[0], AckByte);
        QCOMPARE(answers[1], NackByte);
        ::close(pair[0]);
        ::close(pair[1]);
    }

    void releasesAfterAnEndOfStreamAreRefusedWhenTheConsoleMoved()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        sendFrame(pair[0], key(7, true));
        ::shutdown(pair[0], SHUT_WR); // the worker is gone; the helper wants to release key 7
        FakePort inner;
        int checks = 0;
        auto console = [&checks] { return ++checks == 1; }; // true for the post, false for the release
        ConsoleGuardedPort<FakePort, decltype(console)> port{inner, console};
        QStringList log;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop), int(ExitParentGone));
        QCOMPARE(int(inner.posted.size()), 1); // the down only: no up went into the new console owner's session
        ::close(pair[0]);
        ::close(pair[1]);
    }
    void aPersistentRefusalIsLoggedOncePerWindowWithACount()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        for (int i = 0; i < 8; ++i) sendFrame(pair[0], key(quint16(i), true));
        ::shutdown(pair[0], SHUT_WR);
        FakePort port;
        port.failAfter = 0;
        port.result = 0xe00002c2; // a refusal that is not "console changed"
        qint64 now = 1000;
        int calls = 0;
        const std::function<qint64()> clock = [&now, &calls] { now += (++calls == 6 ? 5000 : 100); return now; }; // the sixth post is past the window
        QStringList log;
        QCOMPARE(runHelperLoop(pair[1], port, [&log](const QString &line) { log << line; }, g_noStop, clock), int(ExitParentGone));
        QCOMPARE(int(log.size()), 2); // eight refusals, two lines (the first, then the one after the window)
        QVERIFY2(log[0].contains(QStringLiteral("(1 refused")), qPrintable(log[0]));
        QVERIFY2(log[1].contains(QStringLiteral("(5 refused")), qPrintable(log[1]));
        ::close(pair[0]);
        ::close(pair[1]);
    }
};

QTEST_GUILESS_MAIN(MacLoginWindowInputLoopTest)
#include "MacLoginWindowInputLoopTest.moc"
