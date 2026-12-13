// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

// AUD-C-1, C-2, C-4, C-5, C-6, C-7: console broker worker lifecycle and
// client admission, driven through a fake launcher (no processes are started)
// and a real worker-side socket where the wire matters.

#include "ConsoleAdmission.h"
#include "ConsoleHostController.h"
#include "ConsoleSeatWatcher.h"
#include "FakeLogindBus.h"
#include "LoginWindowSeat.h"
#include "ConsoleWorkerSession.h"
#include "RdpConnection.h"
#include "Server.h"

#include <QDataStream>
#include <QMouseEvent>
#include <QLocalSocket>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>
#include <unistd.h>

namespace KRdp
{
namespace
{
const quint32 Me = quint32(getuid());

ConsoleSeat::Session user(const QString &id, quint32 uid, bool locked = false)
{
    ConsoleSeat::Session session;
    session.id = id;
    session.uid = uid;
    session.seat = QStringLiteral("seat0");
    session.type = QStringLiteral("wayland");
    session.sessionClass = QStringLiteral("user");
    session.state = QStringLiteral("active");
    session.active = true;
    session.locked = locked;
    return session;
}

ConsoleSeat::Session loginWindowSession()
{
    ConsoleSeat::Session session = user(LoginWindowSeat::sessionId(), 0);
    session.user = QStringLiteral("loginwindow");
    session.loginWindow = true;
    return session;
}

ConsoleSeat::Session greeter(const QString &id, quint32 uid)
{
    auto session = user(id, uid);
    session.sessionClass = QStringLiteral("greeter");
    return session;
}

struct FakeLauncher {
    struct Launch {
        ConsoleHandoff::Target target;
        QString socket;
        QByteArray token;
    };
    QList<Launch> launches;
    QList<int> signals_;
    bool fail = false;

    ConsoleHostController::WorkerLauncher functions()
    {
        return {[this](const ConsoleHandoff::Target &target, const QString &socket, const QByteArray &token, QString *error) {
                    if (fail) {
                        if (error) *error = QStringLiteral("fake launch failure");
                        return false;
                    }
                    launches.append({target, socket, token});
                    return true;
                },
                [this](const QString &, int signal) {
                    signals_.append(signal);
                }};
    }
};

QByteArray foreignVersionHello(int delta = 11)
{
    QByteArray body;
    QDataStream stream(&body, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream << quint16(ConsoleWorkerWire::ProtocolVersion + delta) << quint8(ConsoleWorkerWire::Kind::Hello) << QByteArray("old");
    QByteArray result;
    QDataStream header(&result, QIODevice::WriteOnly);
    header.setByteOrder(QDataStream::BigEndian);
    header << quint32(body.size());
    return result + body;
}
}

// The session-end record among the records a host handed to its connections, or an empty object.
QJsonObject sessionEndOf(const QList<QJsonObject> &records)
{
    for (const QJsonObject &record : records) {
        if (record.value(QStringLiteral("type")).toString() == QStringLiteral("session-end")) return record;
    }
    return {};
}

class ConsoleHostLifecycleTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void zeroReadyLimitStopsARunningReadyTimer()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(60000);
        host.m_readyDeadline.start();
        QVERIFY(host.m_readyDeadline.isActive());
        host.setWorkerReadyLimit(0);
        QVERIFY(!host.m_readyDeadline.isActive());
        QCOMPARE(host.m_readyDeadline.interval(), 0);
    }

    void drainDeadlineTerminatesThenKillsWithoutOverlap()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        QCOMPARE(ConsoleHostController::DrainDeadlineMs, 5000);
        QCOMPARE(ConsoleHostController::KillDeadlineMs, 2000);
        host.m_drainDeadline.setInterval(40); // Injected clock.
        host.m_killDeadline.setInterval(40);

        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        QCOMPARE(launcher.launches.size(), 1);
        const auto first = launcher.launches.first();
        // Per-launch private socket directory (AUD-C-9).
        const QFileInfo directory(QFileInfo(first.socket).path());
        QCOMPARE(directory.permissions() & (QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther),
                 QFileDevice::Permissions{});

        // The worker connects and authenticates but is still starting when
        // the seat changes to the greeter.
        QLocalSocket worker;
        worker.connectToServer(first.socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), Me, first.token}));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_VERIFY(host.m_endpoint.authenticated());

        host.setSeatSessions({greeter(QStringLiteral("c1"), Me)});
        QVERIFY(host.m_handoff.draining());
        QTRY_VERIFY(worker.bytesAvailable() > 0); // Stop reached the authenticated worker.
        ConsoleWorkerWire::Deframer fromBroker;
        bool stopReceived = false, unexpected = false;
        QTRY_VERIFY([&] {
            fromBroker.feed(worker.readAll());
            while (const auto record = fromBroker.next()) {
                if (record->kind == ConsoleWorkerWire::Kind::Stop) stopReceived = true;
                else {
                    // Authenticated pre-Ready display policy is sent before
                    // the drain. It must not demand activity without viewers.
                    const auto display = ConsoleWorkerWire::displayPolicy(*record);
                    unexpected = unexpected || !display || display->active;
                }
            }
            return stopReceived;
        }());
        QVERIFY(!unexpected);

        // Ready while draining must not grant input or start anything.
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTest::qWait(20);
        QVERIFY(!host.m_inputEnabled);
        QVERIFY(!host.m_endpoint.ready());

        // The worker ignores Stop: SIGTERM after the drain deadline, then SIGKILL.
        QTRY_COMPARE(launcher.signals_, (QList<int>{SIGTERM, SIGKILL}));
        QCOMPARE(launcher.launches.size(), 1); // Never two workers at once (AUD-C-7).

        host.workerExited(QStringLiteral("/not/this/launch"));
        QCOMPARE(launcher.launches.size(), 1); // A stale exit does not end the drain.
        host.workerExited(first.socket);
        QCOMPARE(launcher.launches.size(), 2);
        QCOMPARE(launcher.launches.last().target.adapter, ConsoleSeat::Adapter::Greeter);
        QVERIFY(!QFileInfo::exists(directory.filePath())); // Old launch directory removed.
        QVERIFY(!host.m_retryTimer.isActive()); // An intentional drain is not a failure.
    }

    void stopBeforeAuthenticationStillDrains()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        QCOMPARE(launcher.launches.size(), 1);
        host.setSeatSessions({greeter(QStringLiteral("c1"), Me)}); // Before the worker even connected.
        QVERIFY(host.m_endpoint.stopPending());
        QLocalSocket worker;
        worker.connectToServer(launcher.launches.first().socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), Me, launcher.launches.first().token}));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_VERIFY(worker.bytesAvailable() > 0);
        ConsoleWorkerWire::Deframer fromBroker;
        fromBroker.feed(worker.readAll());
        const auto stop = fromBroker.next();
        QVERIFY(stop);
        QCOMPARE(stop->kind, ConsoleWorkerWire::Kind::Stop);
    }

    // OPT-060 M-2/M-8: broker and worker ship together. A worker still speaking the previous wire (17, no HostPointer record) is dropped and backed off like any other foreign version, never half-served.
    void previousWireVersionIsRefused()
    {
        QCOMPARE(ConsoleWorkerWire::ProtocolVersion, quint16(25));
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        QCOMPARE(launcher.launches.size(), 1);
        const auto launch = launcher.launches.last();
        QLocalSocket worker;
        worker.connectToServer(launch.socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(foreignVersionHello(-1));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_COMPARE(worker.state(), QLocalSocket::UnconnectedState);
        QVERIFY(!host.m_inputEnabled);
        host.workerExited(launch.socket);
        QVERIFY(host.m_retryTimer.isActive());
        QCOMPARE(host.m_retryTimer.interval(), 1000);
    }

    // OPT-055 wave 2: a worker that authenticated and then went silent (hung, not exited) is stopped, killed through
    // the existing drain/kill deadlines, and replaced after the usual backoff. No false verdict before the threshold.
    void hungWorkerIsStoppedKilledAndReplaced()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.m_drainDeadline.setInterval(40);
        host.m_killDeadline.setInterval(40);
        qint64 now = 1000;
        host.m_endpoint.setWatchdogClock([&] { return now; });
        host.m_endpoint.setWatchdogInterval(3600 * 1000); // driven by hand below
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        QCOMPARE(launcher.launches.size(), 1);
        const auto launch = launcher.launches.last();
        QLocalSocket worker;
        worker.connectToServer(launch.socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), Me, launch.token}));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_VERIFY(host.m_endpoint.authenticated());

        const int ticks = ConsoleWorkerWire::HeartbeatHungAfterMs / ConsoleWorkerWire::HeartbeatIntervalMs;
        for (int i = 1; i < ticks; ++i) {
            now += ConsoleWorkerWire::HeartbeatIntervalMs;
            host.m_endpoint.watchdogTick();
        }
        QVERIFY(host.m_endpoint.authenticated()); // still trusted one beat before the threshold
        QVERIFY(launcher.signals_.isEmpty());
        QVERIFY(!host.m_retryTimer.isActive());

        now += ConsoleWorkerWire::HeartbeatIntervalMs;
        host.m_endpoint.watchdogTick(); // the verdict
        QTRY_COMPARE(worker.state(), QLocalSocket::UnconnectedState);
        QTRY_COMPARE(launcher.signals_, (QList<int>{SIGTERM, SIGKILL})); // the hung process ignores Stop: the deadlines kill it
        host.workerExited(launch.socket); // reaped
        QVERIFY(!host.m_workerAlive);
        QVERIFY(host.m_retryTimer.isActive()); // crash semantics: backed off, not relaunched in a loop
        QCOMPARE(host.m_retryTimer.interval(), 1000);
        host.m_retryTimer.stop();
        host.retryWorker(); // fire the (injected) retry clock
        QCOMPARE(launcher.launches.size(), 2);
        QVERIFY(launcher.launches.last().socket != launch.socket); // a fresh per-launch socket
    }

    void versionMismatchBacksOff()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        const auto sessions = QList<ConsoleSeat::Session>{user(QStringLiteral("3"), Me)};
        host.setSeatSessions(sessions);
        QCOMPARE(launcher.launches.size(), 1);

        QList<int> delays;
        for (int attempt = 0; attempt < 7; ++attempt) {
            const auto launch = launcher.launches.last();
            QLocalSocket worker;
            worker.connectToServer(launch.socket);
            QVERIFY(worker.waitForConnected(1000));
            worker.write(foreignVersionHello());
            QVERIFY(worker.waitForBytesWritten(1000));
            QTRY_COMPARE(worker.state(), QLocalSocket::UnconnectedState); // Broker dropped it.
            host.workerExited(launch.socket); // The worker's process is reaped.
            QVERIFY(host.m_retryTimer.isActive());
            delays.append(host.m_retryTimer.interval());
            const auto launched = launcher.launches.size();
            // A logind refresh during the backoff must not relaunch early.
            auto refreshed = sessions;
            refreshed.append(greeter(QStringLiteral("c9"), 107)); // Inactive-seat noise.
            refreshed.last().seat = QStringLiteral("seat1");
            host.setSeatSessions(refreshed);
            host.setSeatSessions(sessions);
            QCOMPARE(launcher.launches.size(), launched);
            host.m_retryTimer.stop();
            host.retryWorker(); // Fire the (injected) retry clock.
            QCOMPARE(launcher.launches.size(), launched + 1);
        }
        QCOMPARE(delays, (QList<int>{1000, 2000, 4000, 8000, 16000, 30000, 30000}));

        // Readiness resets the backoff.
        const auto launch = launcher.launches.last();
        QLocalSocket worker;
        worker.connectToServer(launch.socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), Me, launch.token})
                     + ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_VERIFY(host.m_inputEnabled);
        QCOMPARE(host.m_backoff.failures(), 0);
    }

    void backoffLogsOncePerLevel()
    {
        ConsoleWorkerBackoff backoff;
        QList<bool> logged;
        for (int i = 0; i < 8; ++i) logged.append(backoff.next().newLevel);
        QCOMPARE(logged, (QList<bool>{true, true, true, true, true, true, false, false}));
        backoff.reset();
        QCOMPARE(backoff.next().delayMs, 1000);
    }

    void launchFailureRetriesWithBackoff()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        launcher.fail = true;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        QVERIFY(host.m_retryTimer.isActive()); // No logind poll exists to retry for us.
        QVERIFY(!host.m_workerAlive);
        launcher.fail = false;
        host.m_retryTimer.stop();
        host.retryWorker();
        QCOMPARE(launcher.launches.size(), 1);
    }

    void workerExitClearsLeaseAndGreeterIsServed()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        host.m_physicalLeaseActive = true; // Worker vanished before a verified release.
        host.m_consoleCreatorsActive = true;
        host.m_physicalLeaseGeneration = 9;
        host.setSeatSessions({greeter(QStringLiteral("c1"), Me)});
        host.workerExited(launcher.launches.first().socket);
        QVERIFY(!host.m_physicalLeaseActive);
        QVERIFY(!host.m_consoleCreatorsActive);
        QCOMPARE(launcher.launches.size(), 2);
        const auto launch = launcher.launches.last();
        QLocalSocket worker;
        worker.connectToServer(launch.socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("c1"), Me, launch.token})
                     + ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_VERIFY(host.m_inputEnabled); // The greeter is never refused by a stale lease.
    }

    void admissionMatrix()
    {
        using ConsoleAdmission::allowed;
        const ConsoleHandoff::Target desktop{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), 1000};
        const ConsoleHandoff::Target login{ConsoleSeat::Adapter::Greeter, QStringLiteral("c1"), 107};
        QVERIFY(allowed(desktop, false, 1000));   // same uid
        QVERIFY(!allowed(desktop, false, 1001));  // other uid, unlocked desktop
        QVERIFY(allowed(desktop, true, 1001));    // other uid, lock screen only
        QVERIFY(allowed(login, false, 1001));     // greeter: any PAM user
        QVERIFY(allowed(login, false, 1000));
        QVERIFY(!allowed(desktop, false, std::nullopt)); // no PAM identity
        QVERIFY(!allowed(login, false, std::nullopt));
        QVERIFY(!allowed({ConsoleSeat::Adapter::VirtualUser, QStringLiteral("x"), 1000}, false, 1000));
    }

    void admissionIsEnforcedOnStreamingAndSeatChanges()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        QHash<RdpConnection *, quint32> uids;
        host.setUidResolver([&uids](RdpConnection *connection) -> std::optional<quint32> {
            return uids.contains(connection) ? std::optional<quint32>(uids.value(connection)) : std::nullopt;
        });
        QList<QPair<RdpConnection *, quint32>> refused;
        host.setRefuse([&refused](RdpConnection *connection, quint32 errorInfo) {
            refused.append({connection, errorInfo});
        });
        host.setSeatSessions({user(QStringLiteral("3"), 1000, false)});
        // Stock RDP clients (mstsc, FreeRDP, Remmina): no KRDPCTL channel.
        RdpConnection owner(&server, -1);
        RdpConnection intruder(&server, -1);
        RdpConnection anonymous(&server, -1);
        QVERIFY(!owner.hasControlChannel() && !intruder.hasControlChannel() && !anonymous.hasControlChannel());
        uids.insert(&owner, 1000);
        uids.insert(&intruder, 1001);
        for (auto *connection : {&owner, &intruder, &anonymous}) {
            host.addClient(connection);
        }
        const auto idOf = [&host](RdpConnection *connection) -> ConsoleControl::Id {
            for (const auto &client : host.m_clients) {
                if (client->connection == connection) return client->id;
            }
            return 0;
        };
        const auto intruderId = idOf(&intruder);
        Q_EMIT intruder.stateChanged(RdpConnection::State::Streaming);
        QCOMPARE(idOf(&intruder), ConsoleControl::Id(0)); // Refused and removed.
        QVERIFY(!host.m_control.admitted(intruderId));
        QVERIFY(host.m_control.owner() != intruderId);
        Q_EMIT anonymous.stateChanged(RdpConnection::State::Streaming);
        QCOMPARE(idOf(&anonymous), ConsoleControl::Id(0));
        const auto ownerId = idOf(&owner);
        Q_EMIT owner.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(ownerId));
        QVERIFY(host.m_control.ownsControl(ownerId)); // No console-control record needed.
        // Refusals use the standard disconnect reason every client can show.
        QTRY_COMPARE(refused.size(), 2);
        QCOMPARE(refused[0], (QPair<RdpConnection *, quint32>{&intruder, quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES)}));
        QCOMPARE(refused[1], (QPair<RdpConnection *, quint32>{&anonymous, quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES)}));
        // ... and the admitted stock client drives the desktop without KRDPCTL.
        host.m_inputEnabled = true;
        for (const auto &client : host.m_clients) {
            if (client->id == ownerId) client->session->setWorkerActive(true);
        }
        const auto press = std::make_shared<QMouseEvent>(QEvent::MouseButtonPress, QPointF(20, 20), QPointF{}, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        for (const auto &client : host.m_clients) {
            if (client->id == ownerId) client->session->sendEvent(press);
        }
        QCOMPARE(host.m_inputState.releaseAll().size(), 1);
        host.m_inputEnabled = false;

        // Locked desktop: another account may use the lock screen ...
        host.setSeatSessions({user(QStringLiteral("3"), 1000, true)});
        RdpConnection visitor(&server, -1);
        uids.insert(&visitor, 1001);
        host.addClient(&visitor);
        const auto visitorId = idOf(&visitor);
        Q_EMIT visitor.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(visitorId));
        // ... until it is unlocked, when only the owner stays.
        host.setSeatSessions({user(QStringLiteral("3"), 1000, false)});
        QVERIFY(!host.m_control.admitted(visitorId));
        QTRY_COMPARE(refused.size(), 3);
        QCOMPARE(refused.last().first, &visitor);
        QCOMPARE(refused.last().second, quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        QCOMPARE(idOf(&visitor), ConsoleControl::Id(0));
        QVERIFY(host.m_control.admitted(ownerId));

        // Greeter: anyone authenticated; a later desktop of uid 1001 evicts 1000.
        host.setSeatSessions({greeter(QStringLiteral("c1"), 107)});
        RdpConnection other(&server, -1);
        uids.insert(&other, 1001);
        host.addClient(&other);
        const auto otherId = idOf(&other);
        Q_EMIT other.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(otherId));
        QVERIFY(host.m_control.admitted(ownerId));
        host.setSeatSessions({user(QStringLiteral("5"), 1001, false)});
        QVERIFY(host.m_control.admitted(otherId));
        QVERIFY(!host.m_control.admitted(ownerId));
    }

    void unlockThroughSeatWatcherEvictsVisitorPromptly()
    {
        // The real signal path: logind PropertiesChanged on the session's
        // escaped object path -> ConsoleSeatWatcher -> setSeatSessions().
        const QString path = QStringLiteral("/org/freedesktop/login1/session/_33");
        auto logind = std::make_shared<FakeLogindBus::State>();
        logind->sessions = {logindSession(QStringLiteral("3"), path, 1000, QStringLiteral("user"), true)};
        ConsoleSeatWatcher seat(std::make_unique<FakeLogindBus>(logind));
        Server server;
        ConsoleHostController host(&server, {}, {});
        QObject::connect(&seat, &ConsoleSeatWatcher::sessionsChanged, &host, &ConsoleHostController::setSeatSessions);
        QHash<RdpConnection *, quint32> uids;
        host.setUidResolver([&uids](RdpConnection *connection) -> std::optional<quint32> {
            return uids.contains(connection) ? std::optional<quint32>(uids.value(connection)) : std::nullopt;
        });
        QList<RdpConnection *> refused;
        host.setRefuse([&refused](RdpConnection *connection, quint32) {
            refused.append(connection);
        });
        QSignalSpy published(&seat, &ConsoleSeatWatcher::sessionsChanged);
        seat.start();
        QTRY_COMPARE(published.size(), 1);
        QVERIFY(host.m_sessions.first().locked);

        // Another account is admitted while A's desktop shows its lock screen.
        RdpConnection owner(&server, -1);
        RdpConnection visitor(&server, -1);
        uids.insert(&owner, 1000);
        uids.insert(&visitor, 1001);
        host.addClient(&owner);
        host.addClient(&visitor);
        const auto ownerId = host.m_clients.front()->id;
        const auto visitorId = host.m_clients.back()->id;
        Q_EMIT owner.stateChanged(RdpConnection::State::Streaming);
        Q_EMIT visitor.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(ownerId));
        QVERIFY(host.m_control.admitted(visitorId));

        // A unlocks: LockedHint -> false. Well inside the 60 s resync: the watcher's
        // per-session subscription must still be live after its publishes.
        logind->find(QStringLiteral("3"))->locked = false;
        QVERIFY(logind->propertiesChanged(path));
        QTRY_VERIFY_WITH_TIMEOUT(!host.m_control.admitted(visitorId), 1000);
        QVERIFY(host.m_control.admitted(ownerId));
        QTRY_COMPARE(refused, (QList<RdpConnection *>{&visitor}));
    }

    // L1: at the login window only an allow-listed account is admitted, whatever its password was.
    void theLoginWindowAdmitsOnlyAllowListedAccounts()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{501}; });
        quint32 uid = 502;
        host.setUidResolver([&uid](RdpConnection *) -> std::optional<quint32> { return uid; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection stranger(&server, -1);
        host.addClient(&stranger);
        Q_EMIT stranger.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
        uid = 501;
        RdpConnection listed(&server, -1);
        host.addClient(&listed);
        const auto listedId = host.m_clients.back()->id;
        Q_EMIT listed.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(listedId));
        QCOMPARE(refused.size(), 1);
    }

    void anEmptyOrMissingAllowListAdmitsNobodyAndSaysWhy()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{}; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 501; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
        QVERIFY(host.refusalMessage(false).contains(QStringLiteral("allow-list")));
        QVERIFY(!host.refusalMessage(false).contains(QStringLiteral("someone has to be signed in")));
    }

    void withoutAProviderNobodyIsAdmittedAtTheLoginWindow()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 501; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
    }

    void aSignedInUserKeepsTheOldOwnerOnlyRuleEvenForAnAllowListedAccount()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{501, 502}; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 502; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), 501)});
        RdpConnection other(&server, -1);
        host.addClient(&other);
        Q_EMIT other.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
    }

    void ownerOnlyAtTheLoginWindow()
    {
        using ConsoleAdmission::ownerOnly;
        const auto lw = ConsoleHandoff::targetFor({loginWindowSession()});
        QVERIFY(ownerOnly(lw, 501, {501}));
        QVERIFY(!ownerOnly(lw, 502, {501}));
        QVERIFY(!ownerOnly(lw, std::nullopt, {501}));
        QVERIFY(!ownerOnly(lw, 0, {0, 501}));   // root is never a client (A5 M5)
        QVERIFY(!ownerOnly(lw, 501, {}));
        const auto me = ConsoleHandoff::targetFor({user(QStringLiteral("console-501"), 501)});
        QVERIFY(ownerOnly(me, 501, {}));
        QVERIFY(!ownerOnly(me, 502, {502}));
        const auto rootSeat = ConsoleHandoff::targetFor({user(QStringLiteral("console-0"), 0)});
        QVERIFY(!ownerOnly(rootSeat, 0, {0})); // root is never a client, even on a seat that reports uid 0
    }

    // The macOS rule: only the user on the console, locked or not, and nobody without one.
    void ownerOnlyRefusesEveryoneButTheConsoleUser()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        quint32 uid = 1001;
        host.setUidResolver([&uid](RdpConnection *) -> std::optional<quint32> { return uid; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });

        RdpConnection nobodySignedIn(&server, -1);
        host.addClient(&nobodySignedIn);
        Q_EMIT nobodySignedIn.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);

        host.setSeatSessions({user(QStringLiteral("3"), 1000, true)});
        RdpConnection other(&server, -1);
        host.addClient(&other);
        Q_EMIT other.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 2); // Linux would admit this user to a locked desktop

        uid = 1000;
        RdpConnection owner(&server, -1);
        host.addClient(&owner);
        const auto ownerId = host.m_clients.back()->id;
        Q_EMIT owner.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(ownerId));

        host.setSeatSessions({}); // signed out
        QTRY_COMPARE(refused.size(), 3);
        QCOMPARE(refused.last(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        QCOMPARE(host.refusalMessage(false), QStringLiteral("only the user who is signed in at this computer may connect, and someone has to be signed in"));
        host.setOwnerOnly(false);
        QCOMPARE(host.refusalMessage(false), QStringLiteral("this account may not use the physical console now: an unlocked desktop belongs to its own user"));
        QCOMPARE(host.refusalMessage(true), QStringLiteral("the physical console now shows another account's unlocked desktop"));
    }

    // Never a black screen: without a ready worker the client is told, not left waiting.
    void aClientIsRefusedWhenNoWorkerBecomesReady()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(50);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE(refused.size(), 1);
        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_DENIED_CONNECTION));
    }

    // 2b: a worker that reports a missing permission gets the waiting client refused with that reason, not "cannot be captured".
    void aMissingPermissionRefusesTheClientWithItsReason()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(60000); // the ready deadline must not be what refuses this client
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        QList<QJsonObject> sent;
        host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
        host.m_controlChannelOf = [](RdpConnection *) { return true; }; // an own client
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        Q_EMIT host.m_endpoint.permissionMissing(QStringLiteral("screen-recording"));
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 3000);
        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_DENIED_CONNECTION));
        const QJsonObject end = sessionEndOf(sent);
        QCOMPARE(end.value(QStringLiteral("reason")).toString(), QStringLiteral("permission-missing"));
        const QString text = end.value(QStringLiteral("message")).toString();
        QVERIFY2(text.contains(QStringLiteral("Screen & System Audio Recording")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("System Settings")), qPrintable(text));
    }

    // 2b: every refusal sends session-end{reason, message} before the ERRINFO close, so the client can show the reason.
    void aRefusalSendsSessionEndBeforeTheClose()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(50); // no worker becomes ready: the deadline refuses the client
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        host.m_controlChannelOf = [](RdpConnection *) { return true; }; // an own client
        QStringList order;
        QJsonObject sessionEnd;
        host.setRefuse([&order](RdpConnection *, quint32) { order << QStringLiteral("close"); });
        host.m_recordSent = [&](RdpConnection *, const QJsonObject &record) {
            if (record.value(QStringLiteral("type")).toString() == QStringLiteral("session-end")) {
                sessionEnd = record;
                order << QStringLiteral("session-end");
            }
        };
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE_WITH_TIMEOUT(order, QStringList({QStringLiteral("session-end")}), 3000); // the record goes first
        QTest::qWait(100); // the close waits 250 ms: well into the delay, the connection must still be open
        QCOMPARE(order, QStringList({QStringLiteral("session-end")}));
        QTRY_COMPARE_WITH_TIMEOUT(order, QStringList({QStringLiteral("session-end"), QStringLiteral("close")}), 3000);
        QCOMPARE(sessionEnd.value(QStringLiteral("reason")).toString(), QStringLiteral("unavailable"));
        QCOMPARE(sessionEnd.value(QStringLiteral("errorInfo")).toInteger(), qint64(ERRINFO_SERVER_DENIED_CONNECTION));
        QVERIFY(!sessionEnd.value(QStringLiteral("message")).toString().isEmpty());
    }

    // 2b: the owner-only refusal (ERRINFO 0x9, which a client reads as "wrong password") carries its own reason too.
    void aNotOwnerRefusalCarriesItsReasonToo()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 1001; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        QList<QJsonObject> sent;
        host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
        host.m_controlChannelOf = [](RdpConnection *) { return true; }; // an own client
        RdpConnection nobodySignedIn(&server, -1);
        host.addClient(&nobodySignedIn);
        Q_EMIT nobodySignedIn.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 3000);
        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        const QJsonObject end = sessionEndOf(sent);
        QCOMPARE(end.value(QStringLiteral("reason")).toString(), QStringLiteral("not-owner"));
        QCOMPARE(end.value(QStringLiteral("errorInfo")).toInteger(), qint64(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        QVERIFY(!end.value(QStringLiteral("message")).toString().isEmpty());
    }

    // D6: a stock client (no control channel) is closed at once, with no record: exactly as before 2b.
    void aStockClientRefusalHasNoRecordAndNoDelay()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 1001; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        QList<QJsonObject> sent;
        host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
        host.m_controlChannelOf = [](RdpConnection *) { return false; };
        RdpConnection stock(&server, -1);
        host.addClient(&stock);
        Q_EMIT stock.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 150); // well inside the own client's 250 ms delay
        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        QVERIFY(sent.isEmpty());
    }

    // D6: an own client gets the record first and the close only after the delay.
    void anOwnClientRefusalSendsTheRecordThenClosesLate()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setOwnerOnly(true);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 1001; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        QList<QJsonObject> sent;
        host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
        host.m_controlChannelOf = [](RdpConnection *) { return true; };
        RdpConnection own(&server, -1);
        host.addClient(&own);
        Q_EMIT own.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(!sessionEndOf(sent).isEmpty()); // the record is sent synchronously
        QTest::qWait(100); // the close waits 250 ms: the event loop runs, the connection must still be open
        QVERIFY(refused.isEmpty());
        QVERIFY(!sessionEndOf(sent).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 3000); // and it closes after the delay
    }

    // A refusal remembered from a permission failure must not outlive it: a later plain failure is "cannot be captured".
    void aLaterPlainWorkerFailureForgetsTheRememberedPermissionRefusal()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        Q_EMIT host.m_endpoint.permissionMissing(QStringLiteral("screen-recording"));
        QVERIFY(!host.m_workerRefusal.isEmpty());
        // The protocol error of that same failure carries the tag: it stays.
        Q_EMIT host.m_endpoint.protocolError(QStringLiteral("worker failed before confirming capture: permission-missing:screen-recording"));
        QVERIFY(!host.m_workerRefusal.isEmpty());
        // A later crash without the tag clears it.
        Q_EMIT host.m_endpoint.protocolError(QStringLiteral("malformed worker heartbeat"));
        QVERIFY(host.m_workerRefusal.isEmpty());
        QVERIFY(host.m_workerRefusalCode.isEmpty());
    }

    void theNextClientGetsTheWholeReadyLimit()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(2000);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        RdpConnection first(&server, -1);
        host.addClient(&first);
        Q_EMIT first.stateChanged(RdpConnection::State::Streaming);
        QTest::qWait(1200);
        host.removeClient(&first, 0);
        RdpConnection second(&server, -1);
        host.addClient(&second);
        Q_EMIT second.stateChanged(RdpConnection::State::Streaming);
        QTest::qWait(1200); // past the first client's deadline (2000 ms), well before the second's (3200 ms)
        QVERIFY(refused.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 5000);
    }

    void aReadyWorkerEndsTheWait()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(1000);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QLocalSocket worker;
        worker.connectToServer(launcher.launches.first().socket);
        QVERIFY(worker.waitForConnected(1000));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), Me, launcher.launches.first().token}));
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
        QVERIFY(worker.waitForBytesWritten(1000));
        QTRY_VERIFY(host.m_inputEnabled);
        QTest::qWait(1500); // past the limit
        QVERIFY(refused.isEmpty());
    }

    void aPlatformThatAwaitsItsWorkerGetsNoSocketDirectory()
    {
        QTemporaryDir runtime;
        Server server;
        QStringList awaited;
        ConsoleHostController::WorkerLauncher launcher;
        launcher.signal = [](const QString &, int) {};
        launcher.await = [&awaited](const ConsoleHandoff::Target &target, ConsoleWorkerEndpoint &endpoint, QString *name, QString *error) {
            *name = QStringLiteral("launchd-%1").arg(awaited.size() + 1);
            awaited.append(*name);
            return endpoint.expect(*name, target, QByteArray(24, 'm'), error);
        };
        ConsoleHostController host(&server, launcher, runtime.path());
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        QCOMPARE(awaited.size(), 1);
        QVERIFY(QDir(runtime.path()).isEmpty());
        host.workerExited(QStringLiteral("launchd-1"));
        QTRY_COMPARE_WITH_TIMEOUT(awaited.size(), 2, 10000); // the usual back-off, then a new launch
    }

    void switchedOffFeaturesAreNotOffered()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.m_deviceSessionForTest = true;
        QVERIFY(host.deviceSessionAvailable());
        host.setHostFeatures({false, false, false, false, false});
        QVERIFY(!host.deviceSessionAvailable());
    }

    void unadmittedClientReceivesNoConsoleContent()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return 1000; });
        host.setSeatSessions({user(QStringLiteral("3"), 1000, false)});
        RdpConnection admitted(&server, -1);
        RdpConnection pending(&server, -1);
        host.addClient(&admitted);
        host.addClient(&pending);
        auto *admittedClient = host.m_clients.front().get();
        auto *pendingClient = host.m_clients.back().get();
        const auto pendingId = pendingClient->id;
        Q_EMIT admitted.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(admittedClient->id));
        // The race: the session thread has already enabled the pending
        // client's stream, but its main-thread uid check has not run yet.
        host.m_inputEnabled = true;
        admittedClient->session->setWorkerActive(true);
        pendingClient->session->setWorkerActive(true);
        QVERIFY(pendingClient->session->streamActive());
        QVERIFY(!host.m_control.admitted(pendingId));
        int admittedFrames = 0;
        int pendingFrames = 0;
        connect(admittedClient->session.get(), &AbstractSession::frameReceived, this, [&admittedFrames](const VideoFrame &) { ++admittedFrames; });
        connect(pendingClient->session.get(), &AbstractSession::frameReceived, this, [&pendingFrames](const VideoFrame &) { ++pendingFrames; });

        VideoFrame frame;
        frame.size = QSize(1280, 720);
        frame.isKeyFrame = true;
        frame.monitors = {{QRect(0, 0, 1280, 720), true}};
        Q_EMIT host.m_endpoint.frameReceived(frame);
        Q_EMIT host.m_endpoint.frameReceived(frame);
        QCOMPARE(admittedFrames, 2);
        QCOMPARE(pendingFrames, 0);
        // Desktop audio is gated the same way (no observable effect here
        // beyond not crashing; the frame counters above are the assertion).
        Q_EMIT host.m_endpoint.audioReceived(ConsoleWorkerWire::Audio{QByteArray(16, '\0')});

        // Once its uid check admits it, it receives frames.
        Q_EMIT pending.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(pendingId));
        Q_EMIT host.m_endpoint.frameReceived(frame);
        QCOMPARE(pendingFrames, 1);
        QCOMPARE(admittedFrames, 3);
    }

    void disconnectWhileTopologyChangeIsPending()
    {
        Server server;
        ConsoleHostController host(&server, {}, {});
        auto *connection = new RdpConnection(&server, -1);
        // Mimic Server::incomingConnection(): its Closed slot, connected
        // first, deletes the connection inside the emission (src/Server.cpp).
        QObject::connect(connection, &RdpConnection::stateChanged, &server, [connection](RdpConnection::State state) {
            if (state == RdpConnection::State::Closed) delete connection;
        });
        host.addClient(connection);
        const auto id = host.m_clients.front()->id;
        host.m_control.admit(id);
        host.syncControlState();
        host.m_inputEnabled = true;
        host.m_pendingPhysical = ConsoleHostController::PendingPhysical{id, QStringLiteral("req"), 7, host.m_controlGeneration, {}, true};
        host.m_pendingVirtual.reset();
        host.m_pendingTopology.insert(id, QStringLiteral("query"));
        // A control record still queued when the connection disappears.
        Q_EMIT connection->controlRecordReceived(QJsonObject{{QStringLiteral("type"), QStringLiteral("topology-query")},
                                                             {QStringLiteral("v"), 1}, {QStringLiteral("id"), QStringLiteral("late")}});
        Q_EMIT connection->stateChanged(RdpConnection::State::Closed);
        QVERIFY(host.m_clients.empty()); // Removed via destroyed; nothing dangles.
        QVERIFY(!host.m_pendingPhysical);
        QVERIFY(!host.m_pendingTopology.contains(id));
        QVERIFY(!host.m_control.admitted(id));
        QTest::qWait(10); // Deliver the queued record: must be ignored, not dereferenced.
        Q_EMIT host.m_endpoint.outputsReceived({{{QStringLiteral("DP-1"), QRect(0, 0, 1280, 720), 1, true}}});
        host.sendLayouts();
        host.finishTopologyQueries();
    }

    // P10 (R6): at sign-in the login-window worker ends, the user's worker connects 1 to 3 s later. The client stays.
    void aClientSurvivesTheSignInWhenTheWorkerEndsBeforeTheSeatChanges()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60); // the ordinary limit, short on purpose
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        QCOMPARE(launcher.launches.size(), 1);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(clientId));
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target)); // the login-window worker is ready
        QVERIFY(host.m_inputEnabled);

        // Sign-in: launchd stops the login-window worker first, the seat poll notices a second later.
        host.workerExited(launcher.launches.last().socket);
        QVERIFY(!host.m_inputEnabled);
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        QTest::qWait(300); // longer than the ordinary 60 ms limit
        QVERIFY(refused.isEmpty());
        QCOMPARE(host.m_clients.size(), size_t(1));
        QTRY_COMPARE(launcher.launches.size(), 2); // after the backoff step the user's worker is awaited
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::User);
        QCOMPARE(launcher.launches.last().target.uid, Me);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target)); // 1 to 3 s later in life
        QVERIFY(host.m_inputEnabled);
        QVERIFY(host.m_control.admitted(clientId));
        QTest::qWait(300);
        QVERIFY(refused.isEmpty());
    }

    void aClientSurvivesTheSignInWhenTheSeatChangesBeforeTheWorkerEnds()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)}); // seat first
        QVERIFY(host.m_handoff.draining());
        QCOMPARE(launcher.launches.size(), 1); // never two workers
        host.workerExited(launcher.launches.last().socket);
        QCOMPARE(launcher.launches.size(), 2);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::User);
        QTest::qWait(300);
        QVERIFY(refused.isEmpty());
    }

    void aHandOverThatNeverCompletesRefusesTheClientWithAClearMessage()
    {
        for (const bool seatFirst : {false, true}) {
            QTemporaryDir runtime;
            Server server;
            FakeLauncher launcher;
            ConsoleHostController host(&server, launcher.functions(), runtime.path());
            host.setOwnerOnly(true);
            host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
            host.setWorkerReadyLimit(60);
            host.setHandOverReadyLimit(1500);
            host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
            QList<quint32> refused;
            host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
            QList<QJsonObject> sent;
            host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
            host.m_controlChannelOf = [](RdpConnection *) { return true; };
            host.setSeatSessions({loginWindowSession()});
            RdpConnection client(&server, -1);
            host.addClient(&client);
            Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
            host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
            if (seatFirst) {
                host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
                host.workerExited(launcher.launches.last().socket);
            } else {
                host.workerExited(launcher.launches.last().socket);
                host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
            }
            QTest::qWait(300); // five times the ordinary limit
            QVERIFY(refused.isEmpty()); // inside the hand-over limit
            QVERIFY(!host.m_inputEnabled);
            QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 5000);
            QVERIFY(!host.m_inputEnabled);
            const QJsonObject end = sessionEndOf(sent);
            QCOMPARE(end.value(QStringLiteral("reason")).toString(), QStringLiteral("unavailable"));
            QCOMPARE(end.value(QStringLiteral("message")).toString(),
                     QStringLiteral("the computer did not hand its screen over in time after the sign-in or logout; connect again"));
        }
    }

    // Review Focus 4: a user seat that never changed hands keeps the ordinary limit, whatever the hand-over limit is.
    void aPlainSeatKeepsTheOrdinaryReadyLimit()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(60000);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("3"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 1000);
    }

    // The round trip user, login window, user with a client that stays admitted, each leg with its own limit.
    void aListedClientStaysAcrossLogoutAndTheNextSignIn()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        QVERIFY(host.m_inputEnabled);

        host.setSeatSessions({loginWindowSession()}); // logout
        host.workerExited(launcher.launches.last().socket);
        QTRY_COMPARE(launcher.launches.size(), 2);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        QTest::qWait(300); // past the ordinary limit, inside the hand-over limit
        QVERIFY(refused.isEmpty());
        QVERIFY(host.m_control.admitted(clientId));
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        QVERIFY(host.m_inputEnabled);

        host.workerExited(launcher.launches.last().socket); // sign-in again
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        QTest::qWait(300);
        QVERIFY(refused.isEmpty());
        QTRY_COMPARE(launcher.launches.size(), 3);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::User);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        QVERIFY(host.m_inputEnabled);
        QVERIFY(host.m_control.admitted(clientId));
        QVERIFY(refused.isEmpty());
    }

    // Admission at the sign-in side: an allow-listed account that is not the user who signed in must not ride into that desktop.
    void anAllowListedStrangerIsRefusedWhenAnotherUserSignsIn()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        const quint32 other = Me + 1;
        host.setLoginWindowUids([other] { return QSet<quint32>{other}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([other](RdpConnection *) -> std::optional<quint32> { return other; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(clientId));
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)}); // somebody else signs in
        QTRY_COMPARE(refused.size(), 1);
        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        QVERIFY(!host.m_control.admitted(clientId));
    }

    // Review Focus 4: the user's worker reports ready before the old login-window worker has gone: it is not served, two workers never run.
    void aUserWorkerThatIsReadyBeforeTheOldOneHasGoneIsNotServedYet()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        const auto loginWindow = launcher.launches.last().target;
        host.apply(host.m_handoff.workerReady(loginWindow));
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        QVERIFY(host.m_handoff.draining());
        ConsoleHandoff::Target userTarget = host.m_handoff.wantedTarget();
        QCOMPARE(userTarget.kind, ConsoleHandoff::Target::Kind::User);
        host.apply(host.m_handoff.workerReady(userTarget)); // too early: the old worker is still there
        QVERIFY(!host.m_inputEnabled);
        QCOMPARE(launcher.launches.size(), 1);
        QVERIFY(!host.m_handoff.activeTarget().valid()); // nothing serves while the old worker drains
        host.workerExited(launcher.launches.last().socket);
        QCOMPARE(launcher.launches.size(), 2);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::User);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        QVERIFY(host.m_inputEnabled);
        QCOMPARE(host.m_handoff.activeTarget().kind, ConsoleHandoff::Target::Kind::User);
        QVERIFY(host.m_control.admitted(clientId));
        QTest::qWait(300);
        QVERIFY(refused.isEmpty());
    }

    // The brief's logout case: an account that is not on the allow-list is refused at the seat change to the login window.
    void aLogoutRefusesAnAccountThatIsNotOnTheAllowList()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{}; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(clientId));
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.setSeatSessions({loginWindowSession()});
        QTRY_COMPARE(refused.size(), 1);
        QCOMPARE(refused.first(), quint32(ERRINFO_SERVER_INSUFFICIENT_PRIVILEGES));
        QVERIFY(!host.m_control.admitted(clientId));
    }

    // A hand-over that was abandoned must not leave the long limit and the hand-over text for the next client.
    void aLeftHandOverDoesNotLeakIntoALaterClientAtAPlainFailingSeat()
    {
        for (const bool clientLeaves : {true, false}) {
            QTemporaryDir runtime;
            Server server;
            FakeLauncher launcher;
            ConsoleHostController host(&server, launcher.functions(), runtime.path());
            host.setOwnerOnly(true);
            host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
            host.setWorkerReadyLimit(60);
            host.setHandOverReadyLimit(5000);
            host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
            QList<quint32> refused;
            host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
            QList<QJsonObject> sent;
            host.m_recordSent = [&sent](RdpConnection *, const QJsonObject &record) { sent.append(record); };
            host.m_controlChannelOf = [](RdpConnection *) { return true; };
            host.setSeatSessions({loginWindowSession()});
            RdpConnection first(&server, -1);
            host.addClient(&first);
            Q_EMIT first.stateChanged(RdpConnection::State::Streaming);
            host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
            host.workerExited(launcher.launches.last().socket);
            host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
            QVERIFY(host.m_handOver);
            if (clientLeaves) {
                Q_EMIT first.stateChanged(RdpConnection::State::Closed);
                QVERIFY(host.m_clients.empty());
            } else {
                host.m_readyDeadline.setInterval(0);
                host.workerReadyDeadlineElapsed(); // the limit fires
                QTRY_COMPARE(refused.size(), 1);
            }
            QVERIFY(!host.m_handOver);
            sent.clear();
            const int before = refused.size();
            RdpConnection second(&server, -1);
            host.addClient(&second);
            Q_EMIT second.stateChanged(RdpConnection::State::Streaming);
            QTRY_COMPARE_WITH_TIMEOUT(refused.size(), before + 1, 2000); // the plain 60 ms limit, not 5 s
            QCOMPARE(sessionEndOf(sent).value(QStringLiteral("message")).toString(),
                     QStringLiteral("the screen of this computer cannot be captured right now"));
        }
    }

    // One deadline per hand-over: a seat that flaps cannot push the refusal out.
    void aFlappingSeatDoesNotExtendTheHandOverWait()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setWorkerReadyLimit(60);
        host.setHandOverReadyLimit(1500);
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QElapsedTimer sinceFirstChange;
        qint64 refusedAt = -1;
        host.setRefuse([&](RdpConnection *, quint32) { if (refusedAt < 0) refusedAt = sinceFirstChange.elapsed(); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.workerExited(launcher.launches.last().socket);
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        sinceFirstChange.start();
        // Flap every 400 ms for up to 4.8 s. One deadline fires at 1.5 s, so the loop ends early; a deadline
        // restarted by each flap would only fire 1.5 s after the last change (6.3 s), long after the assertion.
        for (int i = 0; i < 12 && refusedAt < 0; ++i) {
            QTest::qWait(400);
            if (refusedAt >= 0) break;
            host.setSeatSessions({(i % 2) ? user(QStringLiteral("console-501"), Me) : user(QStringLiteral("console-502"), Me)});
        }
        QVERIFY2(refusedAt >= 0, "the wait was extended by the flapping seat");
        QVERIFY2(refusedAt < 3000, qPrintable(QString::number(refusedAt))); // limit 1.5 s, 1.5 s of slack
    }

    void aLogoutHandsTheClientBackToTheLoginWindowIfItsAccountIsListed()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{Me}; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        RdpConnection listed(&server, -1);
        host.addClient(&listed);
        Q_EMIT listed.stateChanged(RdpConnection::State::Streaming);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        host.setSeatSessions({loginWindowSession()}); // logout
        QTest::qWait(100);
        QVERIFY(refused.isEmpty()); // the listed account stays
        host.workerExited(launcher.launches.last().socket);
        QTRY_COMPARE(launcher.launches.size(), 2);
        QCOMPARE(launcher.launches.last().target.kind, ConsoleHandoff::Target::Kind::LoginWindow);
        host.apply(host.m_handoff.workerReady(launcher.launches.last().target));
        // The account leaves the allow-list: dropped at the next seat evaluation.
        host.setLoginWindowUids([] { return QSet<quint32>{}; });
        host.setSeatSessions({loginWindowSession()});
        QTRY_COMPARE(refused.size(), 1);
    }

    // The list changes while the client is attached and no seat change follows: the timer evicts it (review A, I1).
    void aListedClientIsDisconnectedWhenItsAccountLeavesTheListWithoutASeatChange()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        QSet<quint32> listed{Me};
        host.setLoginWindowUids([&listed] { return listed; });
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({loginWindowSession()});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(clientId));
        QTest::qWait(1200);
        QVERIFY(refused.isEmpty()); // still listed
        listed.clear();
        QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 2500); // no seat change, no input: only the timer can notice
        QVERIFY(!host.m_control.admitted(clientId));
    }

    void aClientOnAUserSeatIsNotTouchedByTheLoginWindowTimer()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        host.setOwnerOnly(true);
        host.setLoginWindowUids([] { return QSet<quint32>{}; }); // an empty list: the login window would refuse everyone
        host.setUidResolver([](RdpConnection *) -> std::optional<quint32> { return Me; });
        QList<quint32> refused;
        host.setRefuse([&refused](RdpConnection *, quint32 errorInfo) { refused.append(errorInfo); });
        host.setSeatSessions({user(QStringLiteral("console-501"), Me)});
        RdpConnection client(&server, -1);
        host.addClient(&client);
        const auto clientId = host.m_clients.back()->id;
        Q_EMIT client.stateChanged(RdpConnection::State::Streaming);
        QVERIFY(host.m_control.admitted(clientId));
        QTest::qWait(2300);
        QVERIFY(refused.isEmpty());
        QVERIFY(host.m_control.admitted(clientId));
    }

    void withoutAProviderThereIsNoAdmissionTimer()
    {
        QTemporaryDir runtime;
        Server server;
        FakeLauncher launcher;
        ConsoleHostController host(&server, launcher.functions(), runtime.path());
        QVERIFY(!host.m_admissionTimer.isActive()); // Linux: nothing runs
        host.setLoginWindowUids([] { return QSet<quint32>{}; });
        QVERIFY(host.m_admissionTimer.isActive());
        QCOMPARE(host.m_admissionTimer.interval(), 1000);
        host.setLoginWindowUids(nullptr);
        QVERIFY(!host.m_admissionTimer.isActive());
    }
};
}

QTEST_GUILESS_MAIN(KRdp::ConsoleHostLifecycleTest)

#include "ConsoleHostLifecycleTest.moc"
