// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

// The macOS seam wired together, as server/mac/consolehost.cpp wires it: the real ConsoleHostController with the real
// MacWorkerGate as its WorkerLauncher (await / signal / workerExited), a real local socket, the real MacWorker as the
// worker (in this process) or a real separate helper process (perl, as in MacWorkerGateTest). Only the code-signature
// check is a stub (accepts everyone) and the seat list comes from MacConsoleSeat::sessionsFor. Not wired: a started
// Server (no RDP client), launchd, a real console-user query.

#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include <unistd.h>

#include "BrokerLink.h"
#include "ConsoleHostController.h"
#include "MacConsoleSeat.h"
#include "MacWorker.h"
#include "MacWorkerGate.h"
#include "Server.h"
#include "TestPatternSource.h"

namespace KRdp
{
namespace
{
const quint32 Me = quint32(::getuid());

class NoInput : public InputSink
{
public:
    void inject(const ConsoleWorkerWire::Input &, const QPointF &) override {}
    void releaseAll() override {}
};

/// A separate process that connects to the gate's socket (the descriptor survives an exec), says "up" and waits; a line
/// on stdin makes it exec `sleep`. It never sends a Hello: the gate admits it, the controller waits for it.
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
};
}

class MacWorkerSeamTest : public QObject
{
    Q_OBJECT

    struct Rig {
        QTemporaryDir base;
        Server server;
        std::unique_ptr<MacWorkerGate> gate;
        std::unique_ptr<ConsoleHostController> host;
        QString run;

        Rig()
        {
            run = base.filePath(QStringLiteral("run"));
            gate = std::make_unique<MacWorkerGate>(run, ::getuid(), [](const PeerCodeCheck::Peer &, QString *) { return true; });
            QString error;
            if (!gate->listen(&error)) qWarning().noquote() << error;
            ConsoleHostController::WorkerLauncher launcher;
            launcher.signal = [this](const QString &name, int signal) { gate->signalWorker(name, signal); };
            launcher.await = [this](const auto &target, auto &endpoint, QString *name, QString *why) { return gate->await(target, endpoint, name, why); };
            host = std::make_unique<ConsoleHostController>(&server, launcher, run);
            QObject::connect(gate.get(), &MacWorkerGate::workerExited, host.get(), &ConsoleHostController::workerExited, Qt::QueuedConnection);
            host->m_endpoint.setAuthenticationTimeout(60000);
            host->m_drainDeadline.setInterval(40); // injected clocks
            host->m_killDeadline.setInterval(40);
        }
        ~Rig()
        {
            host.reset();
            gate.reset();
        }
        void consoleUser(bool present) { host->setSeatSessions(MacConsoleSeat::sessionsFor(present ? QStringLiteral("tester") : QString(), present ? Me : 0)); }
    };

private Q_SLOTS:
    void aWorkerConnectsAndTheControllerSeesReady()
    {
        Rig rig;
        QSignalSpy attached(rig.gate.get(), &MacWorkerGate::workerAttached);
        rig.consoleUser(true);
        QVERIFY(rig.host->m_workerAlive);
        const QString name = rig.host->m_workerSocket;
        QVERIFY(!name.isEmpty());
        QString error;
        const int fd = BrokerLink::connectToBroker(rig.run, ::getuid(), &error);
        QVERIFY2(fd >= 0, qPrintable(error));
        MacWorker worker(std::make_unique<TestPatternSource>(QSize(320, 240)), std::make_unique<NoInput>(), ConsoleWorkerWire::EncoderCaps{});
        QVERIFY(worker.start(fd, Me));
        QTRY_VERIFY_WITH_TIMEOUT(rig.host->m_endpoint.ready(), 10000);
        QCOMPARE(attached.size(), 1);
        QCOMPARE(attached.first().first().toString(), name);
        QVERIFY(rig.host->m_workerAlive);
        QVERIFY(!rig.host->m_retryTimer.isActive());
    }

    void aWorkerThatDiesIsBackedOffThenRelaunched()
    {
        Rig rig;
        rig.consoleUser(true);
        const QString first = rig.host->m_workerSocket;
        Child child(rig.run);
        QSignalSpy attached(rig.gate.get(), &MacWorkerGate::workerAttached);
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        QVERIFY(rig.host->m_workerAlive);
        child.process.kill();
        QTRY_VERIFY_WITH_TIMEOUT(!rig.host->m_workerAlive, 5000);
        QVERIFY(rig.host->m_retryTimer.isActive()); // crash semantics: backed off, not relaunched in a loop
        QCOMPARE(rig.host->m_retryTimer.interval(), 1000);
        QVERIFY(!rig.host->m_endpoint.authenticated());
        rig.host->m_retryTimer.stop();
        rig.host->retryWorker(); // fire the (injected) retry clock
        QVERIFY(rig.host->m_workerAlive);
        QVERIFY(rig.host->m_workerSocket != first); // a fresh launch
    }

    void aStaleExitIsIgnoredAndTheCurrentExitClosesTheEndpoint()
    {
        Rig rig;
        rig.consoleUser(true);
        const QString name = rig.host->m_workerSocket;
        QString error;
        const int fd = BrokerLink::connectToBroker(rig.run, ::getuid(), &error);
        QVERIFY2(fd >= 0, qPrintable(error));
        QLocalSocket worker;
        QVERIFY(worker.setSocketDescriptor(fd));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{MacConsoleSeat::sessionId(Me), Me, MacWorkerGate::helloToken()}));
        QTRY_VERIFY(rig.host->m_endpoint.authenticated());

        rig.host->workerExited(QStringLiteral("launchd-stale")); // an exit report of an older launch
        QVERIFY(rig.host->m_workerAlive);
        QCOMPARE(rig.host->m_workerSocket, name);
        QVERIFY(rig.host->m_endpoint.authenticated());
        QCOMPARE(worker.state(), QLocalSocket::ConnectedState);

        rig.host->workerExited(name);
        QVERIFY(!rig.host->m_workerAlive);
        QVERIFY(!rig.host->m_endpoint.authenticated());
        QTRY_COMPARE(worker.state(), QLocalSocket::UnconnectedState); // the old endpoint is closed
    }

    void aReplacedLaunchEndsAndItsLateExitDoesNotStopTheSuccessor()
    {
        Rig rig;
        rig.consoleUser(true);
        const QString first = rig.host->m_workerSocket;
        Child child(rig.run);
        QSignalSpy attached(rig.gate.get(), &MacWorkerGate::workerAttached);
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        rig.consoleUser(false); // the console user leaves: drain, then SIGTERM through the gate; the login window takes the console
        QVERIFY(rig.host->m_handoff.draining());
        QTRY_COMPARE_WITH_TIMEOUT(child.process.state(), QProcess::NotRunning, 5000);
        QVERIFY(!rig.host->m_endpoint.authenticated());
        // The successor launch is the login window's worker (a different launch, not yet connected).
        QTRY_VERIFY_WITH_TIMEOUT(rig.host->m_workerAlive && rig.host->m_workerSocket != first, 5000);
        const QString second = rig.host->m_workerSocket;
        QVERIFY(second != first);
        rig.host->workerExited(first); // the late exit of the replaced launch
        QVERIFY(rig.host->m_workerAlive);
        QCOMPARE(rig.host->m_workerSocket, second);
    }

    void anExecEndsTheLaunchAndTheControllerBacksOff()
    {
        Rig rig;
        rig.consoleUser(true);
        Child child(rig.run);
        QSignalSpy attached(rig.gate.get(), &MacWorkerGate::workerAttached);
        QTRY_COMPARE_WITH_TIMEOUT(attached.size(), 1, 10000);
        child.process.write("go\n"); // it becomes `sleep 60`: same pid, new program, connection kept
        QTRY_VERIFY_WITH_TIMEOUT(!rig.host->m_workerAlive, 5000);
        QCOMPARE(child.process.state(), QProcess::Running); // the launch ended; the process itself did not
        QVERIFY(rig.host->m_retryTimer.isActive());
        QVERIFY(!rig.host->m_endpoint.authenticated());
    }
};
}

QTEST_GUILESS_MAIN(KRdp::MacWorkerSeamTest)
#include "MacWorkerSeamTest.moc"
