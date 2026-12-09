// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>
#include <memory>

#include <sys/stat.h>
#include <unistd.h>

#include "BrokerLink.h"
#include "ConsoleWorkerEndpoint.h"
#include "MacWorkerGate.h"

using namespace KRdp;

namespace
{
ConsoleHandoff::Target target(quint32 uid)
{
    ConsoleHandoff::Target result;
    result.sessionId = QStringLiteral("console-%1").arg(uid);
    result.uid = uid;
    result.adapter = ConsoleSeat::Adapter::PhysicalUser;
    return result;
}
const quint32 Me = quint32(::getuid());

/// A real separate process that connects to the gate's socket (the descriptor stays open across an exec), says "up"
/// and waits. A line on its stdin makes it exec `sleep`; it is killed when this object goes away.
struct Child {
    QProcess process;
    explicit Child(const QString &directory)
    {
        process.setProgram(QStringLiteral("/usr/bin/perl"));
        process.setArguments({QStringLiteral("-MSocket"), QStringLiteral("-e"),
                              QStringLiteral("$^F=255; socket(S,PF_UNIX,SOCK_STREAM,0) or die; connect(S,sockaddr_un($ARGV[0])) or die; "
                                             "$|=1; print qq(up\\n); my $l=<STDIN>; exec 'sleep','60' if defined $l; sleep 60;"),
                              directory + QStringLiteral("/worker.sock")});
        process.start();
    }
    ~Child()
    {
        process.kill();
        process.waitForFinished(3000);
    }
    pid_t pid() const { return pid_t(process.processId()); }
};
}

class MacWorkerGateTest : public QObject
{
    Q_OBJECT

    // The tests stand in for root: the directory owner and the broker uid are this user.
    static std::unique_ptr<MacWorkerGate> gate(const QTemporaryDir &base, bool accept, std::shared_ptr<int> calls = {})
    {
        auto result = std::make_unique<MacWorkerGate>(base.filePath(QStringLiteral("run")), ::getuid(),
                                                      [accept, calls](const PeerCodeCheck::Peer &, QString *why) {
                                                          if (calls) ++*calls;
                                                          if (!accept) *why = QStringLiteral("test refusal");
                                                          return accept;
                                                      });
        QString error;
        if (!result->listen(&error)) qWarning().noquote() << error;
        return result;
    }

private Q_SLOTS:
    void theDirectoryAndSocketAreReachableByTheConsoleUser()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        struct stat info{};
        QCOMPARE(::stat(QFile::encodeName(base.filePath(QStringLiteral("run"))).constData(), &info), 0);
        QCOMPARE(info.st_mode & 0777, mode_t(0755));
        QCOMPARE(::stat(QFile::encodeName(subject->socketPath()).constData(), &info), 0);
        QVERIFY(S_ISSOCK(info.st_mode));
    }

    void aWritableDirectoryIsRefused()
    {
        QTemporaryDir base;
        const QByteArray run = QFile::encodeName(base.filePath(QStringLiteral("run")));
        QCOMPARE(::mkdir(run.constData(), 0777), 0);
        QCOMPARE(::chmod(run.constData(), 0777), 0);
        MacWorkerGate subject(QFile::decodeName(run), ::getuid(), {});
        QString error;
        QVERIFY(!subject.listen(&error));
        QVERIFY(!error.isEmpty());
    }

    void anExpectedWorkerIsAdoptedAndAuthenticates()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        QString name;
        QString error;
        QVERIFY2(subject->await(target(Me), endpoint, &name, &error), qPrintable(error));
        QCOMPARE(endpoint.socketName(), name);
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), &error);
        QVERIFY2(fd >= 0, qPrintable(error));
        QLocalSocket worker;
        QVERIFY(worker.setSocketDescriptor(fd));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target(Me).sessionId, Me, MacWorkerGate::helloToken()}));
        QTRY_VERIFY(endpoint.authenticated());
    }

    void aRefusedProgramDoesNotDisturbTheLaunch()
    {
        QTemporaryDir base;
        const auto subject = gate(base, false);
        ConsoleWorkerEndpoint endpoint;
        QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QString error;
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), &error);
        QVERIFY2(fd >= 0, qPrintable(error));
        QLocalSocket stranger;
        QVERIFY(stranger.setSocketDescriptor(fd));
        QTRY_COMPARE(stranger.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(errors.size(), 0);
        QCOMPARE(endpoint.socketName(), name);
        QVERIFY(!endpoint.authenticated());
    }

    void anotherUsersLaunchRefusesUs()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        QVERIFY(subject->await(target(Me + 1), endpoint, nullptr, nullptr));
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), nullptr);
        QVERIFY(fd >= 0);
        QLocalSocket stranger;
        QVERIFY(stranger.setSocketDescriptor(fd));
        QTRY_COMPARE(stranger.state(), QLocalSocket::UnconnectedState);
    }

    void signallingALaunchNobodyJoinedReportsItExited()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        subject->signalWorker(QStringLiteral("launchd-99"), SIGTERM);
        subject->signalWorker(name, SIGTERM);
        QTRY_COMPARE(exited.size(), 1);
        QCOMPARE(exited.first().first().toString(), name);
    }

    void theWorkerDistrustsAForeignDirectory()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        QString error;
        QVERIFY(BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid() + 1, &error) < 0);
        QVERIFY(!error.isEmpty());
        QVERIFY(BrokerLink::connectToBroker(base.filePath(QStringLiteral("nothing")), ::getuid(), &error) < 0);
    }

    void anAdmittedWorkerThatDiesEndsTheLaunch()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        endpoint.setAuthenticationTimeout(60000);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy attached(subject.get(), &MacWorkerGate::workerAttached);
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        Child child(base.filePath(QStringLiteral("run")));
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        QCOMPARE(attached.first().first().toString(), name);
        QCOMPARE(exited.size(), 0);
        child.process.kill();
        QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, 5000);
        QCOMPARE(exited.first().first().toString(), name);
    }

    void signallingAnAdmittedWorkerTerminatesIt()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        endpoint.setAuthenticationTimeout(60000);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy attached(subject.get(), &MacWorkerGate::workerAttached);
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        Child child(base.filePath(QStringLiteral("run")));
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        subject->signalWorker(name, SIGTERM);
        QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(child.process.state(), QProcess::NotRunning, 5000);
        QCOMPARE(child.process.exitStatus(), QProcess::CrashExit); // killed by the signal, not an exit code
    }

    void signallingAWorkerThatAlreadyLeftDoesNotSignalAnyone()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        endpoint.setAuthenticationTimeout(60000);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy attached(subject.get(), &MacWorkerGate::workerAttached);
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        Child child(base.filePath(QStringLiteral("run")));
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        child.process.kill();
        QVERIFY(child.process.waitForFinished(5000));
        // Before the 100 ms poll can notice: the signal path itself must see the exit and report it.
        subject->signalWorker(name, SIGKILL);
        QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, 5000);
        QCOMPARE(exited.first().first().toString(), name);
    }

    void anAdmittedWorkerThatExecsEndsTheLaunch()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint endpoint;
        endpoint.setAuthenticationTimeout(60000);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy attached(subject.get(), &MacWorkerGate::workerAttached);
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        Child child(base.filePath(QStringLiteral("run")));
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        child.process.write("go\n"); // it becomes `sleep 60`, keeping the connection
        QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, 5000);
        QCOMPARE(child.process.state(), QProcess::Running); // the launch ended; the process itself did not
    }

    void aSecondConnectionWhileAttachedIsClosedAndChangesNothing()
    {
        QTemporaryDir base;
        const auto calls = std::make_shared<int>(0);
        const auto subject = gate(base, true, calls);
        ConsoleWorkerEndpoint endpoint;
        endpoint.setAuthenticationTimeout(60000);
        QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
        QString name;
        QVERIFY(subject->await(target(Me), endpoint, &name, nullptr));
        QSignalSpy attached(subject.get(), &MacWorkerGate::workerAttached);
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        Child child(base.filePath(QStringLiteral("run")));
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        QCOMPARE(*calls, 1);
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), nullptr);
        QVERIFY(fd >= 0);
        QLocalSocket second;
        QVERIFY(second.setSocketDescriptor(fd));
        QTRY_COMPARE(second.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(*calls, 1); // refused before the signature was even looked at
        QCOMPARE(exited.size(), 0);
        QCOMPARE(errors.size(), 0);
        // The first worker is still the attached one: signalling it still works.
        subject->signalWorker(name, SIGTERM);
        QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, 5000);
    }

    void aConnectionBeforeAnyLaunchIsClosedWithoutACheck()
    {
        QTemporaryDir base;
        const auto calls = std::make_shared<int>(0);
        const auto subject = gate(base, true, calls);
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), nullptr);
        QVERIFY(fd >= 0);
        QLocalSocket early;
        QVERIFY(early.setSocketDescriptor(fd));
        QTRY_COMPARE(early.state(), QLocalSocket::UnconnectedState);
        QCOMPARE(*calls, 0);
    }

    void aGateWithoutACheckRefusesEveryone()
    {
        QTemporaryDir base;
        MacWorkerGate subject(base.filePath(QStringLiteral("run")), ::getuid(), {});
        QVERIFY(subject.listen(nullptr));
        ConsoleWorkerEndpoint endpoint;
        QVERIFY(subject.await(target(Me), endpoint, nullptr, nullptr));
        const int fd = BrokerLink::connectToBroker(base.filePath(QStringLiteral("run")), ::getuid(), nullptr);
        QVERIFY(fd >= 0);
        QLocalSocket stranger;
        QVERIFY(stranger.setSocketDescriptor(fd));
        QTRY_COMPARE(stranger.state(), QLocalSocket::UnconnectedState);
    }

    void aNewLaunchReplacingAnAttachedOneStopsThatWorker()
    {
        QTemporaryDir base;
        const auto subject = gate(base, true);
        ConsoleWorkerEndpoint first;
        first.setAuthenticationTimeout(60000);
        QString oldName;
        QVERIFY(subject->await(target(Me), first, &oldName, nullptr));
        QSignalSpy attached(subject.get(), &MacWorkerGate::workerAttached);
        QSignalSpy exited(subject.get(), &MacWorkerGate::workerExited);
        Child child(base.filePath(QStringLiteral("run")));
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        ConsoleWorkerEndpoint second;
        QString newName;
        QVERIFY(subject->await(target(Me), second, &newName, nullptr));
        QVERIFY(newName != oldName);
        QTRY_COMPARE_WITH_TIMEOUT(child.process.state(), QProcess::NotRunning, 5000); // the replaced launch's worker was terminated
        QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, 5000);
        QCOMPARE(exited.first().first().toString(), oldName);
        // ... and the new launch is the one that is awaited: nothing is attached to it.
        QCOMPARE(attached.size(), 1);
    }
};

QTEST_GUILESS_MAIN(MacWorkerGateTest)
#include "MacWorkerGateTest.moc"
