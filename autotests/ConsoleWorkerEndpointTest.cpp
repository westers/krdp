// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

#include "ConsoleWorkerEndpoint.h"
#include "LocalPair.h"

using namespace KRdp;

class ConsoleWorkerEndpointTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void authenticatesThenForwardsFrames();
    void rejectsFramesBeforeCaptureReady();
    void rejectsTakeoverBeforeCaptureReady();
    void rejectsWrongWorkerToken();
    void displayDemandRequiresHelloButNotFirstCapture();
    void reportsWorkerFailures_data();
    void reportsWorkerFailures();
    void clipboardCrossesOnlyAfterReadyAndOnlyWhenAllowed();
    void clipboardIdsAreEndpointWideAndForgottenWithTheWorker();
    void clipboardRecordBeforeReadyFailsTheWorker();
    void encoderFailureIsReportedBeforeTheWorkerIsDropped();
    void aMissingPermissionIsReportedBeforeTheWorkerIsDropped();
    void aWorkerThatSendsInputIsRejected();
    void clipboardImagesCrossWithTheirKindAndLimits();
    void clipboardHtmlCrossesWithItsKindAndLimits();
    void fileRecordsCrossOnlyWhenTheFilePolicyAllowsAndAreBounded();
    void filePushRecordsCrossOnlyWhenThePolicyAllowsAndAreBounded();
    void hostPointerIsRelayedAfterReadyAndForgottenWithTheWorker();
    void hostPointerBeforeReadyOrMalformedFailsTheWorker();
    void adoptsOnlyTheExpectedWorker();
    void adoptRefusesAnotherUsersProcess();
};

void ConsoleWorkerEndpointTest::adoptsOnlyTheExpectedWorker()
{
    QTemporaryDir directory;
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    const QByteArray token(24, 'e');

    LocalPair early(directory.filePath(QStringLiteral("a")));
    QVERIFY(early.valid());
    QVERIFY(!endpoint.adopt(early.server)); // nothing is expected: the descriptor is closed
    char byte = 0;
    QCOMPARE(::read(early.client, &byte, 1), ssize_t(0));

    QVERIFY(endpoint.expect(QStringLiteral("launchd-1"), target, token));
    QCOMPARE(endpoint.socketName(), QStringLiteral("launchd-1"));
    LocalPair pair(directory.filePath(QStringLiteral("b")));
    QVERIFY(endpoint.adopt(pair.server));
    LocalPair second(directory.filePath(QStringLiteral("c")));
    QVERIFY(!endpoint.adopt(second.server)); // one worker per launch
    QLocalSocket worker;
    QVERIFY(worker.setSocketDescriptor(pair.client));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target.sessionId, target.uid, token}));
    worker.flush();
    QTRY_VERIFY(endpoint.authenticated());
    ::close(early.client);
    ::close(second.client);
}

void ConsoleWorkerEndpointTest::adoptRefusesAnotherUsersProcess()
{
    QTemporaryDir directory;
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid()) + 1};
    QVERIFY(endpoint.expect(QStringLiteral("launchd-1"), target, QByteArray(24, 'e')));
    QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
    LocalPair pair(directory.filePath(QStringLiteral("a")));
    QVERIFY(!endpoint.adopt(pair.server));
    QCOMPARE(errors.size(), 0); // a stranger never ends the launch
    QCOMPARE(endpoint.socketName(), QStringLiteral("launchd-1"));
    ::close(pair.client);
}

void ConsoleWorkerEndpointTest::reportsWorkerFailures_data()
{
    QTest::addColumn<bool>("ready");
    QTest::addColumn<QByteArray>("reason");
    QTest::newRow("before-ready") << false << QByteArray("unsupported retained monitor arrangement");
    QTest::newRow("after-ready") << true << QByteArray("unsupported retained monitor arrangement");
    QTest::newRow("empty-after-ready") << true << QByteArray();
    QTest::newRow("bounded-after-ready") << true << QByteArray(512, 'x');
}

void ConsoleWorkerEndpointTest::reportsWorkerFailures()
{
    QFETCH(bool, ready);
    QFETCH(QByteArray, reason);
    QTemporaryDir directory;
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    const QByteArray token(24, 'e');
    QVERIFY(endpoint.listen(directory.filePath(QStringLiteral("error.sock")), target, token));
    QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
    QLocalSocket worker;
    worker.connectToServer(endpoint.socketName());
    QVERIFY(worker.waitForConnected());
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target.sessionId, target.uid, token}));
    worker.flush();
    QTRY_VERIFY(endpoint.authenticated());
    if (ready) {
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
        worker.flush();
        QTRY_VERIFY(endpoint.ready());
    }
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error, reason));
    worker.flush();
    QTRY_COMPARE(errors.size(), 1);
    const QString context = ready ? QStringLiteral("worker capture failed") : QStringLiteral("worker failed before confirming capture");
    QCOMPARE(errors.first().first().toString(), reason.isEmpty() ? context : context + QStringLiteral(": ") + QString::fromUtf8(reason.left(256)));
    QVERIFY(!endpoint.ready());
    QTRY_COMPARE(worker.state(), QLocalSocket::UnconnectedState);
}

void ConsoleWorkerEndpointTest::displayDemandRequiresHelloButNotFirstCapture()
{
    QTemporaryDir directory;
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    const QByteArray token(24, 'd');
    QVERIFY(endpoint.listen(directory.filePath(QStringLiteral("wake.sock")), target, token));
    QVERIFY(endpoint.setDisplayPolicy(true, true));
    QLocalSocket worker;
    worker.connectToServer(endpoint.socketName());
    QVERIFY(worker.waitForConnected());
    QTest::qWait(20);
    QCOMPARE(worker.bytesAvailable(), 0); // No pre-authentication policy or input grant.
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target.sessionId, target.uid, token}));
    worker.flush();
    QTRY_VERIFY(endpoint.authenticated());
    QVERIFY(!endpoint.ready());
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    ConsoleWorkerWire::Deframer reader;
    reader.feed(worker.readAll());
    const auto first = reader.next();
    QVERIFY(first);
    const auto wake = ConsoleWorkerWire::displayPolicy(*first);
    QVERIFY(wake && wake->active && wake->wakeEnabled);
    endpoint.setControlState({99, true}); // Input remains gated before Ready.
    QVERIFY(endpoint.setDisplayPolicy(false, false));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    reader.feed(worker.readAll());
    const auto second = reader.next();
    QVERIFY(second);
    const auto release = ConsoleWorkerWire::displayPolicy(*second);
    QVERIFY(release && !release->active && !release->wakeEnabled);
    QVERIFY(release->revision > wake->revision);
    QVERIFY(!reader.next()); // In particular, no early ControlState.
    // Connected but not watching (a minimised client): the wire says connected, not active.
    QVERIFY(endpoint.setDisplayPolicy(false, false, true));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    reader.feed(worker.readAll());
    const auto third = reader.next();
    QVERIFY(third);
    const auto minimised = ConsoleWorkerWire::displayPolicy(*third);
    QVERIFY(minimised && minimised->connected && !minimised->active && !minimised->wakeEnabled);
    QVERIFY(minimised->revision > release->revision);
    endpoint.stopWorker();
    QVERIFY(!endpoint.setDisplayPolicy(true, true));
}

void ConsoleWorkerEndpointTest::authenticatesThenForwardsFrames()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    const QByteArray token(24, 't');
    QVERIFY(endpoint.listen(directory.filePath(QStringLiteral("worker.sock")), target, token));
    const ConsoleWorkerWire::Resize resize{11, 42, QStringLiteral("DP-1"), QSize(1280, 720), 1};
    QVERIFY(!endpoint.resize(resize)); // Never send a display mutation before Ready.
    const ConsoleWorkerWire::Position position{12, 42, QStringLiteral("Virtual-1"), QPoint(1280, 100)};
    QVERIFY(!endpoint.position(position));
    const ConsoleWorkerWire::PositionBatch batch{13, 42, {{QStringLiteral("Virtual-0"), QPoint(1280, 0)},
        {QStringLiteral("Virtual-1"), QPoint(0, 0)}}};
    QVERIFY(!endpoint.positionBatch(batch));
    const ConsoleWorkerWire::ManagedFit fit{14, 42, QStringLiteral("Virtual-0"), QSize(1600, 900), 1.25,
        {{QStringLiteral("Virtual-0"), QStringLiteral("Virtual-1"), 1, 0}}};
    QVERIFY(!endpoint.managedFit(fit));
    const ConsoleWorkerWire::Primary primary{15, 42, QStringLiteral("Virtual-1")};
    QVERIFY(!endpoint.primary(primary));
    const ConsoleWorkerWire::Mixed mixed{16, 42, {
        {ConsoleWorkerWire::MixedOperation::Kind::Move, QStringLiteral("Virtual-1"), QPoint(1280, 100), {}, 1},
        {ConsoleWorkerWire::MixedOperation::Kind::Primary, QStringLiteral("Virtual-1"), {}, {}, 1}}};
    QVERIFY(!endpoint.mixed(mixed));
    const ConsoleWorkerWire::MixedCreate mixedCreate{17, 42, QStringLiteral("Virtual-krdp-added-test"),
        QSize(960, 540), 1, QPoint(2560, 100), {
            {ConsoleWorkerWire::MixedOperation::Kind::Primary, QStringLiteral("Virtual-krdp-added-test"), {}, {}, 1}}};
    QVERIFY(!endpoint.mixedCreate(mixedCreate));
    const ConsoleWorkerWire::PhysicalLayout physical{18, 42, QStringLiteral("console-generation"), 1, true,
        {{QStringLiteral("DP-1"), QSize(1280, 720), QRect(0, 0, 1280, 720), 1, true, 1}},
        {{ConsoleWorkerWire::MixedOperation::Kind::Move, QStringLiteral("DP-1"), QPoint(-100, 0), {}, 1}}};
    QVERIFY(!endpoint.physicalLayout(physical));
    QVERIFY(!endpoint.requestTopology());

    int ready = 0;
    int frames = 0;
    int layouts = 0;
    int topologies = 0;
    quint64 takeoverGeneration = 0;
    connect(&endpoint, &ConsoleWorkerEndpoint::localTakeover, this, [&takeoverGeneration](quint64 generation) {
        takeoverGeneration = generation;
    });
    connect(&endpoint, &ConsoleWorkerEndpoint::outputsReceived, this, [&layouts](const auto &outputs) {
        QCOMPARE(outputs.monitors.first().name, QStringLiteral("DP-1"));
        ++layouts;
    });
    connect(&endpoint, &ConsoleWorkerEndpoint::topologyReceived, this, [&topologies](const auto &topology) {
        QCOMPARE(topology.outputs.first().name, QStringLiteral("DP-1"));
        ++topologies;
    });
    VideoFrame received;
    connect(&endpoint, &ConsoleWorkerEndpoint::workerReady, this, [&ready](const auto &) { ++ready; });
    connect(&endpoint, &ConsoleWorkerEndpoint::frameReceived, this, [&frames, &received](const VideoFrame &frame) {
        ++frames;
        received = frame;
    });

    QLocalSocket worker;
    worker.connectToServer(endpoint.socketName());
    QVERIFY(worker.waitForConnected(1000));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), quint32(getuid()), token}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTest::qWait(20);
    QCOMPARE(ready, 0);
    QVERIFY(!endpoint.ready());
    QVERIFY(!endpoint.setVideoQuality({42, 60}));
    QVERIFY(!endpoint.setMicrophone({42, 7, true}));
    QVERIFY(!endpoint.sendMicrophoneAudio({42, 7, QByteArray(4, 'a')}));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(ready, 1);

    endpoint.setControlState({42, true});
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    ConsoleWorkerWire::Deframer brokerMessages;
    brokerMessages.feed(worker.readAll());
    const auto controlRecord = brokerMessages.next();
    QVERIFY(controlRecord);
    const auto control = ConsoleWorkerWire::controlState(*controlRecord);
    QVERIFY(control);
    QCOMPARE(control->generation, quint64(42));
    QVERIFY(control->active);

    QVERIFY(endpoint.requestTopology());
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto topologyQuery = brokerMessages.next();
    QVERIFY(topologyQuery);
    QCOMPARE(topologyQuery->kind, ConsoleWorkerWire::Kind::TopologyQuery);
    QVERIFY(topologyQuery->payload.isEmpty());

    QSignalSpy positioned(&endpoint, &ConsoleWorkerEndpoint::positionFinished);
    QVERIFY(endpoint.position(position));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto positionRecord = brokerMessages.next();
    QVERIFY(positionRecord);
    QCOMPARE(ConsoleWorkerWire::position(*positionRecord), std::optional<ConsoleWorkerWire::Position>(position));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::PositionResult{12, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(positioned.count(), 1);

    QSignalSpy batchPositioned(&endpoint, &ConsoleWorkerEndpoint::positionBatchFinished);
    QVERIFY(endpoint.positionBatch(batch));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto batchRecord = brokerMessages.next();
    QVERIFY(batchRecord);
    QCOMPARE(ConsoleWorkerWire::positionBatch(*batchRecord), std::optional<ConsoleWorkerWire::PositionBatch>(batch));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::PositionBatchResult{13, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(batchPositioned.count(), 1);

    QSignalSpy fitted(&endpoint, &ConsoleWorkerEndpoint::managedFitFinished);
    QVERIFY(endpoint.managedFit(fit));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto fitRecord = brokerMessages.next();
    QVERIFY(fitRecord);
    QCOMPARE(ConsoleWorkerWire::managedFit(*fitRecord), std::optional<ConsoleWorkerWire::ManagedFit>(fit));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ManagedFitResult{14, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(fitted.count(), 1);

    QSignalSpy primaryChanged(&endpoint, &ConsoleWorkerEndpoint::primaryFinished);
    QVERIFY(endpoint.primary(primary));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto primaryRecord = brokerMessages.next();
    QVERIFY(primaryRecord);
    QCOMPARE(ConsoleWorkerWire::primary(*primaryRecord), std::optional<ConsoleWorkerWire::Primary>(primary));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::PrimaryResult{15, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(primaryChanged.count(), 1);

    QSignalSpy mixedChanged(&endpoint, &ConsoleWorkerEndpoint::mixedFinished);
    QVERIFY(endpoint.mixed(mixed));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto mixedRecord = brokerMessages.next();
    QVERIFY(mixedRecord);
    QCOMPARE(ConsoleWorkerWire::mixed(*mixedRecord), std::optional<ConsoleWorkerWire::Mixed>(mixed));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::MixedResult{16, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(mixedChanged.count(), 1);

    QSignalSpy mixedCreateChanged(&endpoint, &ConsoleWorkerEndpoint::mixedCreateFinished);
    QVERIFY(endpoint.mixedCreate(mixedCreate));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto mixedCreateRecord = brokerMessages.next();
    QVERIFY(mixedCreateRecord);
    QCOMPARE(ConsoleWorkerWire::mixedCreate(*mixedCreateRecord),
        std::optional<ConsoleWorkerWire::MixedCreate>(mixedCreate));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::MixedCreateResult{17, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(mixedCreateChanged.count(), 1);

    QSignalSpy physicalChanged(&endpoint, &ConsoleWorkerEndpoint::physicalLayoutFinished);
    QVERIFY(endpoint.physicalLayout(physical));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto physicalRecord = brokerMessages.next();
    QVERIFY(physicalRecord);
    QCOMPARE(ConsoleWorkerWire::physicalLayout(*physicalRecord),
        std::optional<ConsoleWorkerWire::PhysicalLayout>(physical));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::PhysicalLayoutResult{18, 42, QStringLiteral("unsupported")}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(physicalChanged.count(), 1);
    QSignalSpy leaseReleased(&endpoint, &ConsoleWorkerEndpoint::physicalLeaseReleased);
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::PhysicalLeaseReleased{42, true}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(leaseReleased.count(), 1);
    QCOMPARE(leaseReleased.takeFirst().at(0).value<ConsoleWorkerWire::PhysicalLeaseReleased>(),
        (ConsoleWorkerWire::PhysicalLeaseReleased{42, true}));

    QVERIFY(!endpoint.setVideoQuality({0, 60}));
    QVERIFY(!endpoint.setVideoQuality({42, 101}));
    QVERIFY(endpoint.setVideoQuality({42, 60}));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto qualityRecord = brokerMessages.next();
    QVERIFY(qualityRecord);
    QCOMPARE(ConsoleWorkerWire::videoQuality(*qualityRecord), std::optional<ConsoleWorkerWire::VideoQuality>({42, 60}));

    QVERIFY(endpoint.setMicrophone({42, 7, true}));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto micPolicy = brokerMessages.next();
    QVERIFY(micPolicy);
    QCOMPARE(ConsoleWorkerWire::microphonePolicy(*micPolicy), std::optional<ConsoleWorkerWire::MicrophonePolicy>({42, 7, true}));
    QVERIFY(!endpoint.sendMicrophoneAudio({42, 7, QByteArray(3, 'a')}));
    QVERIFY(endpoint.sendMicrophoneAudio({42, 7, QByteArray(4, 'a')}));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto micAudio = brokerMessages.next();
    QVERIFY(micAudio);
    QCOMPARE(ConsoleWorkerWire::microphoneAudio(*micAudio), std::optional<ConsoleWorkerWire::MicrophoneAudio>({42, 7, QByteArray(4, 'a')}));
    QSignalSpy micReplies(&endpoint, &ConsoleWorkerEndpoint::microphoneFinished);
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::MicrophoneResult{42, 7, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(micReplies.count(), 1);

    QVERIFY(endpoint.resize(resize));
    QTRY_VERIFY(worker.bytesAvailable() > 0);
    brokerMessages.feed(worker.readAll());
    const auto resizeRecord = brokerMessages.next();
    QVERIFY(resizeRecord);
    QCOMPARE(ConsoleWorkerWire::resize(*resizeRecord), std::optional<ConsoleWorkerWire::Resize>(resize));
    QSignalSpy resizeReplies(&endpoint, &ConsoleWorkerEndpoint::resizeFinished);
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ResizeResult{11, 42, {}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(resizeReplies.count(), 1);

    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Outputs{{{QStringLiteral("DP-1"), QRect(0, 0, 1280, 720), 1, true}}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(layouts, 1);
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Topology{{
        {QStringLiteral("DP-1"), QSize(1280, 720), QRect(0, 0, 1280, 720), 1.0, true, 1}}}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(topologies, 1);
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ControlState{42, true}, ConsoleWorkerWire::Kind::LocalTakeover));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(takeoverGeneration, quint64(42));
    quint64 hostChangeGeneration = 0;
    QObject::connect(&endpoint, &ConsoleWorkerEndpoint::hostScreensChanged, &endpoint, [&](quint64 generation) { hostChangeGeneration = generation; });
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ControlState{43, true}, ConsoleWorkerWire::Kind::HostScreensChanged));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(hostChangeGeneration, quint64(43)); // M-8: reaches the broker, distinct from a local takeover
    QCOMPARE(takeoverGeneration, quint64(42));

    VideoFrame sent;
    sent.size = QSize(1280, 720);
    sent.data = "frame";
    sent.isKeyFrame = true;
    worker.write(ConsoleWorkerWire::frame(sent));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(frames, 1);
    QCOMPARE(received.size, sent.size);
    QCOMPARE(received.data, sent.data);
    QVERIFY(received.isKeyFrame);
}

void ConsoleWorkerEndpointTest::rejectsFramesBeforeCaptureReady()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    const QByteArray token(24, 't');
    QVERIFY(endpoint.listen(directory.filePath(QStringLiteral("worker.sock")), target, token));
    int errors = 0;
    connect(&endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&errors](const QString &) { ++errors; });

    QLocalSocket worker;
    worker.connectToServer(endpoint.socketName());
    QVERIFY(worker.waitForConnected(1000));
    VideoFrame premature;
    premature.size = QSize(1, 1);
    premature.data = "not-ready";
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), quint32(getuid()), token}) + ConsoleWorkerWire::frame(premature));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(errors, 1);
    QVERIFY(!endpoint.ready());
}

void ConsoleWorkerEndpointTest::rejectsTakeoverBeforeCaptureReady()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ConsoleWorkerEndpoint endpoint;
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    const QByteArray token(24, 't');
    QVERIFY(endpoint.listen(directory.filePath(QStringLiteral("worker.sock")), target, token));
    QSignalSpy errors(&endpoint, &ConsoleWorkerEndpoint::protocolError);
    QSignalSpy takeovers(&endpoint, &ConsoleWorkerEndpoint::localTakeover);
    QLocalSocket worker;
    worker.connectToServer(endpoint.socketName());
    QVERIFY(worker.waitForConnected(1000));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("3"), quint32(getuid()), token})
                 + ConsoleWorkerWire::frame(ConsoleWorkerWire::ControlState{42, true}, ConsoleWorkerWire::Kind::LocalTakeover));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(errors.count(), 1);
    QCOMPARE(takeovers.count(), 0);
    QVERIFY(!endpoint.ready());
}

void ConsoleWorkerEndpointTest::rejectsWrongWorkerToken()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    ConsoleWorkerEndpoint endpoint;
    // The peer uid must match (AUD-C-9) so this exercises the token check itself.
    const ConsoleHandoff::Target target{ConsoleSeat::Adapter::Greeter, QStringLiteral("1"), quint32(getuid())};
    QVERIFY(endpoint.listen(directory.filePath(QStringLiteral("worker.sock")), target, QByteArray(24, 't')));
    int errors = 0;
    connect(&endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&errors](const QString &) { ++errors; });

    QLocalSocket worker;
    worker.connectToServer(endpoint.socketName());
    QVERIFY(worker.waitForConnected(1000));
    worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("1"), quint32(getuid()), QByteArray(24, 'x')}));
    QVERIFY(worker.waitForBytesWritten(1000));
    QTRY_COMPARE(errors, 1);
    QVERIFY(!endpoint.ready());
}


namespace
{
// A worker that said Hello (and Ready when asked) on a fresh endpoint.
struct ClipboardWorker {
    QTemporaryDir directory;
    ConsoleWorkerEndpoint endpoint;
    ConsoleHandoff::Target target{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("3"), quint32(getuid())};
    QByteArray token = QByteArray(24, 'c');
    QLocalSocket worker;
    ConsoleWorkerWire::Deframer reader;

    bool ok = false;
    void start(bool ready)
    {
        ok = false;
        if (!endpoint.listen(directory.filePath(QStringLiteral("clip.sock")), target, token)) return;
        worker.connectToServer(endpoint.socketName());
        if (!worker.waitForConnected(1000)) return;
        worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{target.sessionId, target.uid, token}));
        worker.flush();
        QTRY_VERIFY_WITH_TIMEOUT(endpoint.authenticated(), 3000);
        if (ready) {
            worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
            worker.flush();
            QTRY_VERIFY_WITH_TIMEOUT(endpoint.ready(), 3000);
        }
        ok = true;
    }
    QList<ConsoleWorkerWire::Record> drain()
    {
        QTest::qWait(30);
        reader.feed(worker.readAll());
        QList<ConsoleWorkerWire::Record> records;
        while (const auto record = reader.next()) records.append(*record);
        return records;
    }
};
}

void ConsoleWorkerEndpointTest::clipboardCrossesOnlyAfterReadyAndOnlyWhenAllowed()
{
    ClipboardWorker w;
    w.start(false);
    QVERIFY(w.ok);
    QSignalSpy offered(&w.endpoint, &ConsoleWorkerEndpoint::clipboardOffered);
    QList<ConsoleWorkerWire::ClipboardData> data;
    QList<ConsoleWorkerWire::ClipboardSetResult> results;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::clipboardDataReceived, this, [&data](const auto &answer) { data.append(answer); });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::clipboardSetFinished, this, [&results](const auto &result) { results.append(result); });
    // Before Ready nothing crosses: the policy is kept and sent once the worker is Ready, and nothing is requested.
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    QCOMPARE(w.endpoint.requestClipboard(), quint64(0));
    QCOMPARE(w.endpoint.setClipboard(1, QStringLiteral("x")), quint64(0));
    QVERIFY(w.drain().isEmpty());
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
    w.worker.flush();
    QTRY_VERIFY(w.endpoint.ready());
    auto records = w.drain();
    QCOMPARE(records.size(), 1);
    const auto policy = ConsoleWorkerWire::clipboardPolicy(records.first());
    QVERIFY(policy && policy->hostToClient && policy->clientToHost && policy->controlGeneration == 1 && policy->revision >= 1);

    // An identical policy is not resent; a change bumps the revision.
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    QVERIFY(w.drain().isEmpty());
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, false, true, false));
    records = w.drain();
    QCOMPARE(records.size(), 1);
    const auto changed = ConsoleWorkerWire::clipboardPolicy(records.first());
    QVERIFY(changed && changed->revision > policy->revision && !changed->clientToHost && changed->locked);

    // A set is refused while client to host is off, and under another control generation.
    QCOMPARE(w.endpoint.setClipboard(1, QStringLiteral("x")), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    w.drain();
    QCOMPARE(w.endpoint.setClipboard(2, QStringLiteral("x")), quint64(0));
    QCOMPARE(w.endpoint.setClipboard(1, QString(ConsoleWorkerWire::MaxClipboardBytes + 1, QLatin1Char('a'))), quint64(0));
    const auto setId = w.endpoint.setClipboard(1, QStringLiteral("from the client"));
    QVERIFY(setId);
    const auto requestId = w.endpoint.requestClipboard(1000);
    QVERIFY(requestId && requestId != setId); // one counter for both
    records = w.drain();
    QCOMPARE(records.size(), 2);
    const auto sent = ConsoleWorkerWire::clipboardSet(records.at(0));
    QVERIFY(sent && sent->setId == setId && sent->text == QStringLiteral("from the client"));
    const auto asked = ConsoleWorkerWire::clipboardRequest(records.at(1));
    QVERIFY(asked && asked->requestId == requestId && asked->maxBytes == 1000);

    // The worker's answers reach the broker; an answer for an id never issued is dropped without failing the worker.
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardData{requestId + 100, 1, ConsoleWorkerWire::ClipboardStatus::Ok, QStringLiteral("nobody asked")}));
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardData{requestId, 1, ConsoleWorkerWire::ClipboardStatus::Ok, QStringLiteral("host text")}));
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardSetResult{setId, ConsoleWorkerWire::ClipboardSetStatus::Written}));
    w.worker.flush();
    QTRY_COMPARE(data.size(), 1);
    QCOMPARE(data.first().text, QStringLiteral("host text"));
    QTRY_COMPARE(results.size(), 1);
    QVERIFY(w.endpoint.ready());

    // Offers: newest only, and only while the policy allows host to client.
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardOffer{5, 1}));
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardOffer{4, 1})); // older: dropped
    w.worker.flush();
    QTRY_COMPARE(offered.size(), 1);
    QCOMPARE(offered.first().first().toULongLong(), quint64(5));
    QVERIFY(w.endpoint.setClipboardPolicy(1, false, true, false, false));
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardOffer{6, 1}));
    w.worker.flush();
    QTest::qWait(60);
    QCOMPARE(offered.size(), 1); // denied: never forwarded
    // GAP-G1 (wire 23): "nothing is offered any more" (flags 0) grants nothing and is forwarded whatever the policy says.
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardOffer{7, 0}));
    w.worker.flush();
    QTRY_COMPARE(offered.size(), 2);
    QCOMPARE(offered.last().first().toULongLong(), quint64(7));
    QCOMPARE(offered.last().at(1).value<quint8>(), quint8(0));
    QCOMPARE(w.endpoint.requestClipboard(), quint64(0)); // and nothing is requested
    QVERIFY(w.endpoint.ready());
}

void ConsoleWorkerEndpointTest::clipboardIdsAreEndpointWideAndForgottenWithTheWorker()
{
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    int data = 0;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::clipboardDataReceived, this, [&data](const auto &) { ++data; });
    QVERIFY(w.endpoint.setClipboardPolicy(3, true, true, false, false));
    w.drain();
    const auto first = w.endpoint.requestClipboard();
    QVERIFY(first);
    // At most eight requests wait for the worker; a ninth is refused instead of queued.
    for (int i = 0; i < 7; ++i) QVERIFY(w.endpoint.requestClipboard());
    QCOMPARE(w.endpoint.requestClipboard(), quint64(0));
    // The worker goes away: everything it was asked is forgotten, policy included.
    w.worker.disconnectFromServer();
    QTRY_VERIFY(!w.endpoint.ready());
    QVERIFY(!w.endpoint.clipboardPolicy());
    QCOMPARE(w.endpoint.requestClipboard(), quint64(0));
    // A new worker cannot answer an id from before it, and ids keep increasing.
    QLocalSocket again;
    again.connectToServer(w.endpoint.socketName());
    QVERIFY(again.waitForConnected(1000));
    again.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{w.target.sessionId, w.target.uid, w.token}));
    again.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Ready));
    again.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardData{first, 1, ConsoleWorkerWire::ClipboardStatus::Ok, QStringLiteral("late")}));
    again.flush();
    QTRY_VERIFY(w.endpoint.ready());
    QTest::qWait(60);
    QCOMPARE(data, 0);
    QVERIFY(w.endpoint.setClipboardPolicy(3, true, true, false, false));
    QTest::qWait(30);
    const auto next = w.endpoint.requestClipboard();
    QVERIFY(next > first + 7);
}

// OPT-084 (wire 24): an Error record tagged encoder-failed says why the capture ended; any other Error stays a plain failure.
void ConsoleWorkerEndpointTest::encoderFailureIsReportedBeforeTheWorkerIsDropped()
{
    for (const bool tagged : {true, false}) {
        ClipboardWorker w;
        w.start(true);
        QVERIFY(w.ok);
        QStringList order;
        QStringList reasons;
        connect(&w.endpoint, &ConsoleWorkerEndpoint::encoderFailed, this, [&](const QString &reason) { order << QStringLiteral("encoder"); reasons << reason; });
        connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&](const QString &) { order << QStringLiteral("error"); });
        w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error,
                                                tagged ? QByteArrayLiteral("encoder-failed: av1 encoder stopped") : QByteArrayLiteral("screencast failed")));
        w.worker.flush();
        QTRY_VERIFY(order.contains(QStringLiteral("error")));
        QCOMPARE(order, tagged ? QStringList({QStringLiteral("encoder"), QStringLiteral("error")}) : QStringList({QStringLiteral("error")}));
        if (tagged) QCOMPARE(reasons, QStringList{QStringLiteral("av1 encoder stopped")});
        QVERIFY(!w.endpoint.ready());
    }
}

// 2b: an Error record tagged permission-missing says what macOS refused, before the worker is dropped.
void ConsoleWorkerEndpointTest::aMissingPermissionIsReportedBeforeTheWorkerIsDropped()
{
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QStringList order;
    QStringList details;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::permissionMissing, this, [&](const QString &detail) { order << QStringLiteral("permission"); details << detail; });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::encoderFailed, this, [&](const QString &) { order << QStringLiteral("encoder"); });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&](const QString &) { order << QStringLiteral("error"); });
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error, QByteArrayLiteral("permission-missing: screen-recording,accessibility")));
    w.worker.flush();
    QTRY_VERIFY(order.contains(QStringLiteral("error")));
    QCOMPARE(order, QStringList({QStringLiteral("permission"), QStringLiteral("error")}));
    QCOMPARE(details, QStringList{QStringLiteral("screen-recording,accessibility")});
    QVERIFY(!w.endpoint.ready());
}

// OPT-084 (wire 24): the worker never sends Input (only receives it); one that does is a protocol error, not an ignored record.
void ConsoleWorkerEndpointTest::aWorkerThatSendsInputIsRejected()
{
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    int errors = 0;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&errors](const QString &) { ++errors; });
    ConsoleWorkerWire::Input input;
    input.type = ConsoleWorkerWire::Input::Type::Mouse;
    input.eventType = QEvent::MouseMove;
    input.position = QPointF(1, 2);
    w.worker.write(ConsoleWorkerWire::frame(input));
    w.worker.flush();
    QTRY_COMPARE(errors, 1);
    QVERIFY(!w.endpoint.ready());
}

void ConsoleWorkerEndpointTest::clipboardRecordBeforeReadyFailsTheWorker()
{
    ClipboardWorker w;
    w.start(false);
    QVERIFY(w.ok);
    int errors = 0;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&errors](const QString &) { ++errors; });
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::ClipboardOffer{1, 1}));
    w.worker.flush();
    QTRY_COMPARE(errors, 1);
    QVERIFY(!w.endpoint.ready());
}

// OPT-072 (wire 19).
void ConsoleWorkerEndpointTest::clipboardImagesCrossWithTheirKindAndLimits()
{
    using namespace ConsoleWorkerWire;
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QSignalSpy offered(&w.endpoint, &ConsoleWorkerEndpoint::clipboardOffered);
    QList<ClipboardData> data;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::clipboardDataReceived, this, [&data](const auto &answer) { data.append(answer); });
    const QByteArray png(2000, 'p');
    // Nothing without a policy; client to host off refuses a set, host to client off refuses a request.
    QCOMPARE(w.endpoint.requestClipboardImage(), quint64(0));
    QCOMPARE(w.endpoint.setClipboardImage(1, png), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, false, false, false));
    w.drain();
    QCOMPARE(w.endpoint.setClipboardImage(1, png), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, false, true, false, false));
    w.drain();
    QCOMPARE(w.endpoint.requestClipboardImage(), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    w.drain();
    // Bounds: empty, over 16 MiB, another generation; and a request over the image limit.
    QCOMPARE(w.endpoint.setClipboardImage(1, {}), quint64(0));
    QCOMPARE(w.endpoint.setClipboardImage(1, QByteArray(MaxClipboardImageBytes + 1, 'p')), quint64(0));
    QCOMPARE(w.endpoint.setClipboardImage(2, png), quint64(0));
    QCOMPARE(w.endpoint.requestClipboardImage(0), quint64(0));
    QCOMPARE(w.endpoint.requestClipboardImage(MaxClipboardImageBytes + 1), quint64(0));
    QCOMPARE(w.endpoint.requestClipboard(MaxClipboardBytes + 1), quint64(0)); // text keeps its own limit

    const auto setId = w.endpoint.setClipboardImage(1, png);
    const auto requestId = w.endpoint.requestClipboardImage();
    QVERIFY(setId && requestId && setId != requestId);
    auto records = w.drain();
    QCOMPARE(records.size(), 2);
    const auto sent = clipboardSet(records.at(0));
    QVERIFY(sent && sent->kind == ClipboardKind::Image && sent->image == png && sent->setId == setId);
    const auto asked = clipboardRequest(records.at(1));
    QVERIFY(asked && asked->kind == ClipboardKind::Image && asked->requestId == requestId && asked->maxBytes == MaxClipboardImageBytes);

    // The answer must be of the kind that was asked: a text answer to an image request is not passed on; the client
    // gets a prompt refusal instead (a "gone" of the asked kind), and the id is forgotten.
    w.worker.write(frame(ClipboardData{requestId, 1, ClipboardStatus::Ok, QStringLiteral("text"), ClipboardKind::Text, {}}));
    w.worker.write(frame(ClipboardData{requestId, 1, ClipboardStatus::Ok, {}, ClipboardKind::Image, png}));
    w.worker.flush();
    QTRY_COMPARE(data.size(), 1);
    QTest::qWait(80);
    QCOMPARE(data.size(), 1); // the late right-kind answer for the forgotten id is dropped
    QCOMPARE(data.first().kind, ClipboardKind::Image);
    QCOMPARE(data.first().status, ClipboardStatus::Gone);
    QVERIFY(data.first().image.isEmpty() && data.first().text.isEmpty());
    QVERIFY(w.endpoint.ready());
    data.clear();
    // A right answer reaches the broker with its picture.
    const auto second = w.endpoint.requestClipboardImage(1000);
    QVERIFY(second);
    w.drain();
    w.worker.write(frame(ClipboardData{second, 1, ClipboardStatus::Ok, {}, ClipboardKind::Image, png}));
    w.worker.flush();
    QTRY_COMPARE(data.size(), 1);
    QCOMPARE(data.first().kind, ClipboardKind::Image);
    QCOMPARE(data.first().image, png);
    // An offer says what it covers.
    w.worker.write(frame(ClipboardOffer{9, ClipboardOfferImage}));
    w.worker.write(frame(ClipboardOffer{10, ClipboardOfferText | ClipboardOfferImage}));
    w.worker.flush();
    QTRY_COMPARE(offered.size(), 2);
    QCOMPARE(offered.at(0).at(1).value<quint8>(), ClipboardOfferImage);
    QCOMPARE(offered.at(1).at(1).value<quint8>(), quint8(ClipboardOfferText | ClipboardOfferImage));
    // Eight requests at most wait for the worker, images included.
    for (int i = 0; i < 8; ++i) QVERIFY(w.endpoint.requestClipboardImage());
    QCOMPARE(w.endpoint.requestClipboardImage(), quint64(0));
    QVERIFY(w.endpoint.ready());
}

// OPT-077 (wire 20).
// OPT-078 (wire 21): the broker side of host-to-client files.
void ConsoleWorkerEndpointTest::fileRecordsCrossOnlyWhenTheFilePolicyAllowsAndAreBounded()
{
    using namespace ConsoleWorkerWire;
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QList<ClipboardData> data;
    QList<FileReadResult> reads;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::clipboardDataReceived, this, [&data](const auto &answer) { data.append(answer); });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::fileReadFinished, this, [&reads](const auto &result) { reads.append(result); });
    // Without the file flag nothing is asked or locked, whatever the clipboard policy says.
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    w.drain();
    QCOMPARE(w.endpoint.requestClipboardFiles(true), quint64(0));
    QCOMPARE(w.endpoint.readFile(1, 0, 0, 100), quint64(0));
    QVERIFY(!w.endpoint.lockFiles(1, 5));
    // The login screen cannot be given the flag (the endpoint drops it).
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, true, true, true));
    auto records = w.drain();
    QCOMPARE(records.size(), 1);
    QVERIFY(!clipboardPolicy(records.first())->filesHostToClient && !clipboardPolicy(records.first())->filesClientToHost);
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false, true, false));
    records = w.drain();
    QVERIFY(clipboardPolicy(records.first())->filesHostToClient && !clipboardPolicy(records.first())->filesClientToHost);

    // The descriptor is asked for with its option; the answer must be of kind Files.
    const auto listId = w.endpoint.requestClipboardFiles(true);
    QVERIFY(listId);
    records = w.drain();
    QCOMPARE(records.size(), 1);
    const auto asked = clipboardRequest(records.first());
    QVERIFY(asked && asked->kind == ClipboardKind::Files && asked->hugeFiles && asked->requestId == listId && asked->maxBytes == MaxClipboardFileListBytes);
    ClipboardData answer;
    answer.requestId = listId;
    answer.seq = 4;
    answer.status = ClipboardStatus::Ok;
    answer.kind = ClipboardKind::Files;
    answer.files = ClipboardFileDescriptor::encode({{QStringLiteral("a.txt"), false, 10, std::nullopt}}).data;
    answer.skipped = 2;
    w.worker.write(frame(answer));
    w.worker.write(frame(ClipboardOffer{4, ClipboardOfferFiles}));
    w.worker.flush();
    QTRY_COMPARE(data.size(), 1);
    QCOMPARE(data.first().files, answer.files);
    QCOMPARE(data.first().skipped, 2u);
    QCOMPARE(data.first().seq, quint64(4));

    // Locks, reads, cancels cross as records; reads are bounded and numbered.
    QVERIFY(w.endpoint.lockFiles(4, 77));
    QVERIFY(w.endpoint.unlockFiles(77));
    QCOMPARE(w.endpoint.readFile(0, 0, 0, 10), quint64(0)); // no offer
    QCOMPARE(w.endpoint.readFile(4, 0, 0, 0), quint64(0)); // no bytes
    QCOMPARE(w.endpoint.readFile(4, 0, 0, MaxFileReadBytes + 1), quint64(0));
    QCOMPARE(w.endpoint.readFile(4, 0, ~quint64(0) - 5, 10), quint64(0)); // would overflow
    const auto first = w.endpoint.readFile(4, 0, 0x1'0000'0000ULL + 5, 256 * 1024);
    const auto second = w.endpoint.readFile(4, 1, 0, 100);
    QVERIFY(first && second && first != second);
    QVERIFY(w.endpoint.cancelFiles(4));
    records = w.drain();
    QCOMPARE(records.size(), 5);
    QCOMPARE(fileLock(records.at(0)), (std::optional<FileLock>(FileLock{4, 77})));
    QCOMPARE(fileUnlock(records.at(1)), (std::optional<FileUnlock>(FileUnlock{77})));
    QCOMPARE(fileRead(records.at(2))->offset, quint64(0x1'0000'0000ULL + 5)); // 64-bit offsets cross intact
    QCOMPARE(fileRead(records.at(2))->length, quint32(256 * 1024));
    QCOMPARE(fileRead(records.at(3))->index, quint32(1));
    QCOMPARE(fileCancel(records.at(4)), (std::optional<FileCancel>(FileCancel{4})));

    // An answer reaches the broker only for a read it issued and did not cancel; the cancel above dropped both.
    w.worker.write(frame(FileReadResult{first, FileReadStatus::Ok, QByteArray(256 * 1024, 'x')}));
    w.worker.flush();
    QTest::qWait(50);
    QCOMPARE(reads.size(), 0);
    const auto third = w.endpoint.readFile(4, 0, 0, 100);
    QVERIFY(third);
    w.drain();
    w.worker.write(frame(FileReadResult{third + 100, FileReadStatus::Ok, QByteArray(100, 'y')})); // nobody asked
    w.worker.write(frame(FileReadResult{third, FileReadStatus::Changed, {}}));
    w.worker.write(frame(FileReadResult{third, FileReadStatus::Ok, QByteArray(100, 'y')})); // a second answer to the same read
    w.worker.flush();
    QTRY_COMPARE(reads.size(), 1);
    QTest::qWait(50);
    QCOMPARE(reads.size(), 1);
    QCOMPARE(reads.first().status, FileReadStatus::Changed);
    // Too many reads in flight are refused; cancel(0) forgets them all.
    for (int i = 0; i < ConsoleWorkerEndpoint::MaxFileReads; ++i) QVERIFY(w.endpoint.readFile(4, 0, quint64(i), 1));
    QCOMPARE(w.endpoint.readFile(4, 0, 0, 1), quint64(0));
    QVERIFY(w.endpoint.cancelFiles(0));
    QVERIFY(w.endpoint.readFile(4, 0, 0, 1));
    // The policy turning files off stops everything again.
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false, false, false));
    w.drain();
    QCOMPARE(w.endpoint.readFile(4, 0, 0, 1), quint64(0));
    QVERIFY(!w.endpoint.lockFiles(4, 78));
    QCOMPARE(w.endpoint.requestClipboardFiles(false), quint64(0));
    // A malformed file record is a protocol error, not a shrug.
    QSignalSpy errors(&w.endpoint, &ConsoleWorkerEndpoint::protocolError);
    w.worker.write(frame(Kind::FileRead, QByteArray(5, 'x')));
    w.worker.flush();
    QTRY_VERIFY(!errors.isEmpty() || !w.endpoint.ready());
}

// OPT-078 phase 3 (wire 22): the broker side of client-to-host files.
void ConsoleWorkerEndpointTest::filePushRecordsCrossOnlyWhenThePolicyAllowsAndAreBounded()
{
    using namespace ConsoleWorkerWire;
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QList<FilePushReply> replies;
    QList<FilePushAck> acks;
    QList<FilePushState> states;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::filePushReplied, this, [&replies](const auto &r) { replies.append(r); });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::filePushAcked, this, [&acks](const auto &r) { acks.append(r); });
    connect(&w.endpoint, &ConsoleWorkerEndpoint::filePushStateChanged, this, [&states](const auto &r) { states.append(r); });
    const auto descriptor = ClipboardFileDescriptor::encode({{QStringLiteral("a.txt"), false, 10, std::nullopt}, {QStringLiteral("dir"), true, 0, std::nullopt}}).data;

    // Without the client-to-host file flag nothing is offered or sent, whatever else the clipboard policy says.
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    w.drain();
    QCOMPARE(w.endpoint.offerPushFiles(descriptor, true, 0), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false, true, false)); // host to client only
    w.drain();
    QCOMPARE(w.endpoint.offerPushFiles(descriptor, true, 0), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, false, false, false, false, true)); // the file flag is a subset of its direction: the endpoint drops it
    auto records = w.drain();
    QVERIFY(!clipboardPolicy(records.first())->filesClientToHost);
    QCOMPARE(w.endpoint.offerPushFiles(descriptor, true, 0), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false, false, true));
    w.drain();

    // Bounds: no descriptor, no entries, a torn descriptor, one over the limit.
    QCOMPARE(w.endpoint.offerPushFiles({}, true, 0), quint64(0));
    QCOMPARE(w.endpoint.offerPushFiles(QByteArray(4, '\0'), true, 0), quint64(0));
    QCOMPARE(w.endpoint.offerPushFiles(descriptor.left(descriptor.size() - 1), true, 0), quint64(0));
    QCOMPARE(w.endpoint.offerPushFiles(QByteArray(4 + 592 * ClipboardFileLimits::MaxEntries + 592, '\0'), true, 0), quint64(0));

    const auto seq = w.endpoint.offerPushFiles(descriptor, true, 5ULL << 30);
    QVERIFY(seq);
    records = w.drain();
    QCOMPARE(records.size(), 1);
    const auto offered = filePushOffer(records.first());
    QVERIFY(offered);
    QCOMPARE(offered->seq, seq);
    QVERIFY(offered->hugeFiles);
    QCOMPARE(offered->reserveBytes, quint64(5ULL << 30));
    QCOMPARE(offered->descriptor, descriptor);
    // Bytes cannot be sent before the worker accepted.
    const QByteArray bytes(1000, 'x');
    QVERIFY(!w.endpoint.pushFileData(seq, 0, 0, bytes));
    // A reply for a transfer nobody offered is dropped; the real one is passed on.
    w.worker.write(frame(FilePushReply{seq + 50, true, FilePushReason::None, 1, 1, 0, 10, 0, 0}));
    w.worker.write(frame(FilePushReply{seq, true, FilePushReason::None, 1, 1, 0, 10, 0, 0}));
    w.worker.write(frame(FilePushReply{seq, true, FilePushReason::None, 1, 1, 0, 10, 0, 0})); // a second answer to the same offer
    w.worker.flush();
    QTRY_COMPARE(replies.size(), 1);
    QTest::qWait(50);
    QCOMPARE(replies.size(), 1);
    QCOMPARE(replies.first().seq, seq);

    // Data: numbered by the broker's seq, 64-bit offsets, bounded.
    QVERIFY(!w.endpoint.pushFileData(0, 0, 0, bytes));
    QVERIFY(!w.endpoint.pushFileData(seq + 1, 0, 0, bytes)); // not ours
    QVERIFY(!w.endpoint.pushFileData(seq, 0, 0, {}));
    QVERIFY(!w.endpoint.pushFileData(seq, 0, 0, QByteArray(MaxFileReadBytes + 1, 'x')));
    QVERIFY(!w.endpoint.pushFileData(seq, 0, ~quint64(0) - 5, bytes)); // would overflow
    QVERIFY(w.endpoint.pushFileData(seq, 0, 0x1'0000'0000ULL + 5, bytes));
    records = w.drain();
    QCOMPARE(records.size(), 1);
    QCOMPARE(filePushData(records.first())->offset, quint64(0x1'0000'0000ULL + 5));
    QCOMPARE(filePushData(records.first())->data, bytes);

    // Acks and states reach the broker only for a transfer it started.
    w.worker.write(frame(FilePushAck{seq, 0, 0x1'0000'0005ULL, 1000, ClipboardFileFetch::AckStatus::Ok}));
    w.worker.write(frame(FilePushAck{seq + 9, 0, 0, 10, ClipboardFileFetch::AckStatus::Ok}));
    w.worker.write(frame(FilePushState{seq, FilePushPhase::Staging, FilePushReason::None, 100, 1000}));
    w.worker.write(frame(FilePushState{seq + 9, FilePushPhase::Staging, FilePushReason::None, 100, 1000}));
    w.worker.flush();
    QTRY_COMPARE(acks.size(), 1);
    QTRY_COMPARE(states.size(), 1);
    QTest::qWait(50);
    QCOMPARE(acks.size(), 1);
    QCOMPARE(states.size(), 1);
    // A terminal state ends the transfer: no more bytes for it.
    w.worker.write(frame(FilePushState{seq, FilePushPhase::Failed, FilePushReason::NoSpace, 100, 1000}));
    w.worker.flush();
    QTRY_COMPARE(states.size(), 2);
    QVERIFY(!w.endpoint.pushFileData(seq, 0, 0, bytes));

    // A refusal also ends it, and its numbers (a full disk) arrive.
    const auto second = w.endpoint.offerPushFiles(descriptor, false, 0);
    QVERIFY(second && second != seq);
    w.drain();
    w.worker.write(frame(FilePushReply{second, false, FilePushReason::NoSpace, 0, 0, 0, 12ULL << 30, 3ULL << 30, 14ULL << 30}));
    w.worker.flush();
    QTRY_COMPARE(replies.size(), 2);
    QCOMPARE(replies.last().neededBytes, quint64(14ULL << 30));
    QVERIFY(!w.endpoint.pushFileData(second, 0, 0, bytes));

    // A few transfers at most wait at once; cancel frees one, cancel(0) frees all, and says why.
    QList<quint64> live;
    for (int i = 0; i < ConsoleWorkerEndpoint::MaxPushOffers; ++i) {
        live.append(w.endpoint.offerPushFiles(descriptor, true, 0));
        QVERIFY(live.last());
    }
    QCOMPARE(w.endpoint.offerPushFiles(descriptor, true, 0), quint64(0));
    w.drain();
    QVERIFY(w.endpoint.cancelPushFiles(live.first(), FilePushCancelReason::Replaced));
    QVERIFY(w.endpoint.offerPushFiles(descriptor, true, 0));
    QVERIFY(w.endpoint.cancelPushFiles(0, FilePushCancelReason::ConnectionEnded));
    records = w.drain();
    QCOMPARE(filePushCancel(records.at(records.size() - 3)), (std::optional<FilePushCancel>(FilePushCancel{live.first(), FilePushCancelReason::Replaced})));
    QCOMPARE(filePushCancel(records.last()), (std::optional<FilePushCancel>(FilePushCancel{0, FilePushCancelReason::ConnectionEnded})));
    // After cancel(0) an answer to the old transfers is dropped.
    w.worker.write(frame(FilePushReply{live.at(1), true, FilePushReason::None, 1, 1, 0, 10, 0, 0}));
    w.worker.flush();
    QTest::qWait(50);
    QCOMPARE(replies.size(), 2);

    // The policy losing the flag stops offers and bytes; a malformed record is a protocol error.
    const auto third = w.endpoint.offerPushFiles(descriptor, true, 0);
    QVERIFY(third);
    w.drain();
    w.worker.write(frame(FilePushReply{third, true, FilePushReason::None, 1, 1, 0, 10, 0, 0}));
    w.worker.flush();
    QTRY_COMPARE(replies.size(), 3);
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false, false, false));
    w.drain();
    QVERIFY(!w.endpoint.pushFileData(third, 0, 0, bytes));
    QCOMPARE(w.endpoint.offerPushFiles(descriptor, true, 0), quint64(0));
    QSignalSpy errors(&w.endpoint, &ConsoleWorkerEndpoint::protocolError);
    w.worker.write(frame(Kind::FilePushAck, QByteArray(5, 'x')));
    w.worker.flush();
    QTRY_VERIFY(!errors.isEmpty() || !w.endpoint.ready());
}

void ConsoleWorkerEndpointTest::clipboardHtmlCrossesWithItsKindAndLimits()
{
    using namespace ConsoleWorkerWire;
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QSignalSpy offered(&w.endpoint, &ConsoleWorkerEndpoint::clipboardOffered);
    QList<ClipboardData> data;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::clipboardDataReceived, this, [&data](const auto &answer) { data.append(answer); });
    const QByteArray html("<p>caf\xC3\xA9</p>");
    QCOMPARE(w.endpoint.requestClipboardHtml(), quint64(0));
    QCOMPARE(w.endpoint.setClipboardRich(1, QStringLiteral("t"), html), quint64(0));
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, false, false, false));
    w.drain();
    QCOMPARE(w.endpoint.setClipboardRich(1, QStringLiteral("t"), html), quint64(0)); // client to host off
    QVERIFY(w.endpoint.setClipboardPolicy(1, false, true, false, false));
    w.drain();
    QCOMPARE(w.endpoint.requestClipboardHtml(), quint64(0)); // host to client off
    QVERIFY(w.endpoint.setClipboardPolicy(1, true, true, false, false));
    w.drain();
    // Bounds: empty html, over 8 MiB, over-long text, another generation; a request over the html limit.
    QCOMPARE(w.endpoint.setClipboardRich(1, {}, {}), quint64(0));
    QCOMPARE(w.endpoint.setClipboardRich(1, {}, QByteArray(MaxClipboardHtmlBytes + 1, 'h')), quint64(0));
    QCOMPARE(w.endpoint.setClipboardRich(1, QString(MaxClipboardBytes + 1, QLatin1Char('a')), html), quint64(0));
    QCOMPARE(w.endpoint.setClipboardRich(2, {}, html), quint64(0));
    QCOMPARE(w.endpoint.requestClipboardHtml(0), quint64(0));
    QCOMPARE(w.endpoint.requestClipboardHtml(MaxClipboardHtmlBytes + 1), quint64(0));

    const auto setId = w.endpoint.setClipboardRich(1, QStringLiteral("caf\u00e9"), html);
    const auto requestId = w.endpoint.requestClipboardHtml();
    QVERIFY(setId && requestId && setId != requestId);
    const auto records = w.drain();
    QCOMPARE(records.size(), 2);
    const auto sent = clipboardSet(records.at(0));
    QVERIFY(sent && sent->kind == ClipboardKind::Html && sent->html == html && sent->text == QStringLiteral("caf\u00e9") && sent->setId == setId);
    const auto asked = clipboardRequest(records.at(1));
    QVERIFY(asked && asked->kind == ClipboardKind::Html && asked->requestId == requestId && asked->maxBytes == MaxClipboardHtmlBytes);

    // A right-kind answer reaches the broker with its document; an offer says it covers HTML.
    w.worker.write(frame(ClipboardData{requestId, 1, ClipboardStatus::Ok, {}, ClipboardKind::Html, {}, html}));
    w.worker.write(frame(ClipboardOffer{9, ClipboardOfferText | ClipboardOfferHtml}));
    w.worker.flush();
    QTRY_COMPARE(data.size(), 1);
    QCOMPARE(data.first().kind, ClipboardKind::Html);
    QCOMPARE(data.first().html, html);
    QTRY_COMPARE(offered.size(), 1);
    QCOMPARE(offered.at(0).at(1).value<quint8>(), quint8(ClipboardOfferText | ClipboardOfferHtml));
    // A text answer to an html request is a prompt "gone" of the asked kind, not a hang.
    const auto second = w.endpoint.requestClipboardHtml(1000);
    QVERIFY(second);
    w.drain();
    data.clear();
    w.worker.write(frame(ClipboardData{second, 1, ClipboardStatus::Ok, QStringLiteral("text"), ClipboardKind::Text, {}, {}}));
    w.worker.flush();
    QTRY_COMPARE(data.size(), 1);
    QCOMPARE(data.first().kind, ClipboardKind::Html);
    QCOMPARE(data.first().status, ClipboardStatus::Gone);
    QVERIFY(data.first().html.isEmpty());
    QVERIFY(w.endpoint.ready());
    // Eight requests at most wait for the worker.
    for (int i = 0; i < 8; ++i) QVERIFY(w.endpoint.requestClipboardHtml());
    QCOMPARE(w.endpoint.requestClipboardHtml(), quint64(0));
}

// OPT-071 (wire 18).
void ConsoleWorkerEndpointTest::hostPointerIsRelayedAfterReadyAndForgottenWithTheWorker()
{
    ClipboardWorker w;
    w.start(true);
    QVERIFY(w.ok);
    QList<ConsoleWorkerWire::HostPointer> seen;
    connect(&w.endpoint, &ConsoleWorkerEndpoint::hostPointerReceived, this, [&seen](const ConsoleWorkerWire::HostPointer &pointer) { seen.append(pointer); });
    QVERIFY(!w.endpoint.hostPointer());
    w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::HostPointer{100, 200, true}) + ConsoleWorkerWire::frame(ConsoleWorkerWire::HostPointer{101, 201, false}));
    w.worker.flush();
    QTRY_COMPARE(seen.size(), 2);
    QCOMPARE(seen.first(), (ConsoleWorkerWire::HostPointer{100, 200, true}));
    QCOMPARE(w.endpoint.hostPointer(), std::optional(ConsoleWorkerWire::HostPointer{101, 201, false}));
    QVERIFY(w.endpoint.ready()); // an ordinary record does not disturb the worker
    w.worker.disconnectFromServer();
    QTRY_VERIFY(!w.endpoint.ready());
    QVERIFY(!w.endpoint.hostPointer());
}

void ConsoleWorkerEndpointTest::hostPointerBeforeReadyOrMalformedFailsTheWorker()
{
    {
        ClipboardWorker w;
        w.start(false);
        QVERIFY(w.ok);
        int errors = 0;
        connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&errors](const QString &) { ++errors; });
        w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::HostPointer{1, 2, true}));
        w.worker.flush();
        QTRY_COMPARE(errors, 1);
        QVERIFY(!w.endpoint.ready());
    }
    {
        ClipboardWorker w;
        w.start(true);
        QVERIFY(w.ok);
        int errors = 0;
        QString why;
        connect(&w.endpoint, &ConsoleWorkerEndpoint::protocolError, this, [&](const QString &reason) { ++errors; why = reason; });
        w.worker.write(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::HostPointer, QByteArray(5, 'x')));
        w.worker.flush();
        QTRY_COMPARE(errors, 1);
        QVERIFY(why.contains(QStringLiteral("host pointer")));
    }
}

QTEST_GUILESS_MAIN(ConsoleWorkerEndpointTest)

#include "ConsoleWorkerEndpointTest.moc"
