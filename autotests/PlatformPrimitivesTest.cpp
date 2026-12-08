// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "PlatformPrimitives.h"

using namespace KRdp;

class PlatformPrimitivesTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void secureZeroClearsTheBuffer()
    {
        char secret[] = "hunter2";
        Platform::secureZero(secret, sizeof(secret));
        for (const char c : secret) {
            QCOMPARE(c, '\0');
        }
    }

    void peerOfALocalPairIsUs()
    {
        int pair[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
        const auto peer = Platform::peerUserId(pair[0]);
        ::close(pair[0]);
        ::close(pair[1]);
        QVERIFY(peer);
        QCOMPARE(*peer, uint32_t(::getuid()));
    }

    void invalidSocketHasNoPeer()
    {
        QVERIFY(!Platform::peerUserId(-1));
    }

    void listenerSocketIsNonBlockingAndCloseOnExec()
    {
        const int fd = Platform::listenerSocket();
        QVERIFY(fd >= 0);
        QVERIFY(::fcntl(fd, F_GETFL) & O_NONBLOCK);
        QVERIFY(::fcntl(fd, F_GETFD) & FD_CLOEXEC);
        ::close(fd);
    }

    void pathAndSignalKeepTheirValues()
    {
        QCOMPARE(Platform::pathInDirectory(7, "worker"), QByteArray("/proc/self/fd/7/worker"));
        QCOMPARE(Platform::stallBacktraceSignal(), SIGRTMIN + 5);
    }
};

QTEST_GUILESS_MAIN(PlatformPrimitivesTest)
#include "PlatformPrimitivesTest.moc"
