// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "LocalPair.h"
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
        // A listen/connect pair: macOS records no peer credentials for socketpair().
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = Platform::peerUserId(pair.server);
        ::close(pair.server);
        ::close(pair.client);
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

    void bindsInTheHeldDirectoryNotAtItsPath()
    {
        QTemporaryDir base;
        const QByteArray held = QFile::encodeName(base.filePath(QStringLiteral("held")));
        const QByteArray moved = QFile::encodeName(base.filePath(QStringLiteral("moved")));
        QCOMPARE(::mkdir(held.constData(), 0700), 0);
        const int directory = ::open(held.constData(), O_RDONLY | O_DIRECTORY);
        QVERIFY(directory >= 0);
        QCOMPARE(::rename(held.constData(), moved.constData()), 0);
        QCOMPARE(::mkdir(held.constData(), 0700), 0); // a decoy at the old path
        const int listener = Platform::listenerSocket();
        QVERIFY(listener >= 0);
        QCOMPARE(Platform::bindInDirectory(listener, directory, "worker"), 0);
        struct stat info{};
        QCOMPARE(::lstat(QByteArray(moved + "/worker").constData(), &info), 0);
        QVERIFY(S_ISSOCK(info.st_mode));
        QVERIFY(::lstat(QByteArray(held + "/worker").constData(), &info) != 0);

        const int second = Platform::listenerSocket();
        QCOMPARE(Platform::bindInDirectory(second, directory, "worker"), EADDRINUSE);
        QCOMPARE(Platform::bindInDirectory(second, directory, "a/b"), ENAMETOOLONG);
        QCOMPARE(Platform::bindInDirectory(second, directory, QByteArray(200, 'x')), ENAMETOOLONG);
        ::close(second);
        ::close(listener);
        ::close(directory);
    }

    void countsOpenDescriptors()
    {
        const Platform::DescriptorCounter counter;
        const int before = counter.count();
        QVERIFY(before > 0);
        const int fd = ::open("/dev/null", O_RDONLY);
        QCOMPARE(counter.count(), before + 1);
        ::close(fd);
        QCOMPARE(counter.count(), before);
    }

    void stallSignalMatchesItsName()
    {
#ifdef Q_OS_LINUX
        QCOMPARE(Platform::stallBacktraceSignal(), SIGRTMIN + 5);
        QCOMPARE(QByteArray(Platform::stallBacktraceSignalName()), QByteArray("SIGRTMIN+5"));
#else
        QCOMPARE(Platform::stallBacktraceSignal(), SIGUSR2);
        QCOMPARE(QByteArray(Platform::stallBacktraceSignalName()), QByteArray("SIGUSR2"));
#endif
    }

#ifdef Q_OS_LINUX
    void linuxAlwaysLetsTheManagerOpenDrdynvc()
    {
        // Linux keeps FreeRDP's own behaviour whether or not the client has joined, and never asks.
        bool asked = false;
        QVERIFY(Platform::autoOpenDynamicChannel([&asked]() {
            asked = true;
            return false;
        }));
        QVERIFY(!asked);
    }
#endif
};

QTEST_GUILESS_MAIN(PlatformPrimitivesTest)
#include "PlatformPrimitivesTest.moc"
