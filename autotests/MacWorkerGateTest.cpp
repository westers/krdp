// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>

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
}

class MacWorkerGateTest : public QObject
{
    Q_OBJECT

    // The tests stand in for root: the directory owner and the broker uid are this user.
    static std::unique_ptr<MacWorkerGate> gate(const QTemporaryDir &base, bool accept)
    {
        auto result = std::make_unique<MacWorkerGate>(base.filePath(QStringLiteral("run")), ::getuid(),
                                                      [accept](const PeerCodeCheck::Peer &, QString *why) {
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
};

QTEST_GUILESS_MAIN(MacWorkerGateTest)
#include "MacWorkerGateTest.moc"
