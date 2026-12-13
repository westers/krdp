// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include <QTest>

#include "ConsoleWorkerWire.h"
#include "LoginWindowSeat.h"
#include "ConsoleMicrophoneWire.h"
#include "ConsoleCameraWire.h"

using namespace KRdp;
using namespace KRdp::ConsoleWorkerWire;

class ConsoleWorkerWireTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void deframesSplitAndCoalescedRecords();
    void roundTripsEncodedFrame();
    void roundTripsNormalizedInput();
    void roundTripsMediaAndPcm();
    void roundTripsOutputs();
    void rejectsInvalidOutputs();
    void roundTripsControlGeneration();
    void roundTripsResizeAndRejectsMalformedRequests();
    void rejectsOversizedRecord();
    void helloAcceptsUidZeroOnlyForTheLoginWindow();
    void videoQualityIsBoundedAndGenerationScoped();
    void microphoneRecordsAreBoundedAndCorrelated();
    void cameraRecordsAreBoundedAndCorrelated();
    void positionRecordsAreBoundedAndCorrelated();
    void positionBatchRecordsAreBoundedAndCorrelated();
    void managedFitRecordsAreBoundedAndCorrelated();
    void primaryRecordsAreBoundedAndCorrelated();
    void mixedRecordsAreBoundedAndCorrelated();
    void mixedCreateRecordsAreBoundedAndCorrelated();
    void physicalLayoutRecordsRequireConsentAndCompleteBefore();
    void addVirtualRecordsAreBoundedAndCorrelated();
    void encoderRecordsRoundTripAndAreBounded();
    void displayPolicyCarriesConnected();
    void encoderStatsRoundTripAndAreBounded();
    void chromaCostsRoundTripAndAreBounded();
    void captureSelectionAndWireBounds();
    void consoleVirtualPolicyTupleIsBounded();
    void consoleVirtualMappedPolicyRoundTripsAndIsStrict();
    void removeVirtualRecordsRequireOwnedName();
    void readOnlyTopologyRecordIsBounded();
    void clipboardRecordsRoundTripAndAreBounded();
    void clipboardGatesAreStrict();
    void clipboardImageRecordsRoundTripAndAreBounded();
    void clipboardImageGatesAreStrict();
    void clipboardHtmlRecordsRoundTripAndAreBounded();
    void clipboardRichSetKeepsTheTextExact_data();
    void clipboardRichSetKeepsTheTextExact();
    void clipboardHtmlGatesAreStrict();
    void fileRecordsRoundTripAndAreBounded();
    void wireTwentyIsRefused();
    void clearedClipboardOfferRoundTripsAndWireTwentyTwoIsRefused();
    void wireTwentyOneIsRefused();
    void filePushRecordsRoundTripAndAreBounded();
    void filePushGateIsStrict();
    void fileGatesAreStrict();
    void fileClipboardRecordsCarryFilesAndPolicy();
    void protocolVersionIsTwenty();
    void heartbeatAndLocalReclaimRecordsAreStrict();
    void hostPointerRecordIsStrictAndCarriesNoInputData();
    void wireSeventeenIsRefused();
    void wireSixteenIsRefused();
};

void ConsoleWorkerWireTest::managedFitRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const ManagedFit request{17, 9, QStringLiteral("Virtual-0"), QSize(1600, 900), 1.25,
        {{QStringLiteral("Virtual-0"), QStringLiteral("Virtual-1"), 1, 100},
         {QStringLiteral("Virtual-1"), QStringLiteral("Virtual-2"), 3, 0}}};
    const ManagedFitResult answer{17, 9, QStringLiteral("capture failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(managedFit(*first), std::optional<ManagedFit>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!managedFit(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(managedFitResult(*second), std::optional<ManagedFitResult>(answer));
    for (const auto &invalid : {ManagedFit{0, 9, request.output, request.pixels, request.scale, request.relations},
                                ManagedFit{17, 9, request.output, QSize(1601, 900), request.scale, request.relations},
                                ManagedFit{17, 9, request.output, request.pixels, 0.5, request.relations},
                                ManagedFit{17, 9, request.output, request.pixels, request.scale,
                                    {{QStringLiteral("Virtual-0"), QStringLiteral("Virtual-1"), 4, 0}}},
                                ManagedFit{17, 9, request.output, request.pixels, request.scale,
                                    {{QStringLiteral("Virtual-0"), QStringLiteral("Virtual-1"), 1, 0},
                                     {QStringLiteral("Virtual-2"), QStringLiteral("Virtual-1"), 1, 0}}}}) {
        reader.feed(frame(invalid));
        const auto bad = reader.next();
        QVERIFY(bad);
        QVERIFY(!managedFit(*bad));
    }
}

void ConsoleWorkerWireTest::primaryRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const Primary request{19, 9, QStringLiteral("Virtual-1")};
    const PrimaryResult answer{19, 9, QStringLiteral("readback failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(primary(*first), std::optional<Primary>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!primary(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(primaryResult(*second), std::optional<PrimaryResult>(answer));
    for (const auto &bad : {Primary{0, 9, request.output}, Primary{19, 0, request.output},
                            Primary{19, 9, QStringLiteral("../Virtual-1")}}) {
        reader.feed(frame(bad));
        const auto record = reader.next();
        QVERIFY(record);
        QVERIFY(!primary(*record));
    }
}

void ConsoleWorkerWireTest::mixedRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const Mixed request{21, 9, {
        {MixedOperation::Kind::Resize, QStringLiteral("Virtual-0"), {}, QSize(1600, 900), 1.25},
        {MixedOperation::Kind::Move, QStringLiteral("Virtual-1"), QPoint(1280, 100), {}, 1},
        {MixedOperation::Kind::Primary, QStringLiteral("Virtual-1"), {}, {}, 1}}};
    const MixedResult answer{21, 9, QStringLiteral("readback mismatch")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(mixed(*first), std::optional<Mixed>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!mixed(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(mixedResult(*second), std::optional<MixedResult>(answer));
    for (const auto &bad : {Mixed{0, 9, request.operations}, Mixed{21, 0, request.operations},
                            Mixed{21, 9, {{MixedOperation::Kind::Primary, QStringLiteral("Virtual-1"), {}, {}, 1}}},
                            Mixed{21, 9, {{MixedOperation::Kind::Move, QStringLiteral("../bad"), QPoint(0, 0), {}, 1},
                                request.operations[1]}},
                            Mixed{21, 9, {{MixedOperation::Kind::Resize, QStringLiteral("Virtual-0"), {}, QSize(1601, 900), 1.25},
                                request.operations[1]}}}) {
        reader.feed(frame(bad));
        const auto record = reader.next();
        QVERIFY(record);
        QVERIFY(!mixed(*record));
    }
}

void ConsoleWorkerWireTest::physicalLayoutRecordsRequireConsentAndCompleteBefore()
{
    Deframer reader;
    const PhysicalLayout request{31, 9, QStringLiteral("console-generation-1"), 4, true,
        {{QStringLiteral("DP-1"), QSize(1600, 900), QRect(0, 0, 1280, 720), 1.25, true, 1},
         {QStringLiteral("HDMI-A-1"), QSize(1280, 720), QRect(1280, 100, 1280, 720), 1, false, 2}},
        {{MixedOperation::Kind::Move, QStringLiteral("HDMI-A-1"), QPoint(-1280, 100), {}, 1},
         {MixedOperation::Kind::Resize, QStringLiteral("DP-1"), {}, QSize(1920, 1080), 1}}};
    const PhysicalLayoutResult answer{31, 9, QStringLiteral("capture failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(physicalLayout(*first), std::optional<PhysicalLayout>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!physicalLayout(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(physicalLayoutResult(*second), std::optional<PhysicalLayoutResult>(answer));
    const PhysicalLeaseReleased released{9, true};
    reader.feed(frame(released));
    const auto releaseRecord = reader.next();
    QVERIFY(releaseRecord);
    QCOMPARE(physicalLeaseReleased(*releaseRecord), std::optional<PhysicalLeaseReleased>(released));
    auto invalidRelease = *releaseRecord;
    invalidRelease.payload.chop(1);
    QVERIFY(!physicalLeaseReleased(invalidRelease));
    reader.feed(frame(PhysicalLeaseReleased{0, false}));
    QVERIFY(!physicalLeaseReleased(*reader.next()));

    auto bad = request;
    bad.allowPhysicalChange = false;
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
    bad = request;
    bad.before[1].priority = 1;
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
    bad = request;
    bad.before[1].name = QStringLiteral("Virtual-1");
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
    bad = request;
    bad.before[0].logical.setWidth(1600); // Native pixels cannot masquerade as scaled logical size.
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
    bad = request;
    bad.operations[0].output = QStringLiteral("unknown");
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
    bad = request;
    bad.operations.append(bad.operations.first());
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
    bad = request;
    bad.operations[0].globalLogical.setX(-32769);
    reader.feed(frame(bad));
    QVERIFY(!physicalLayout(*reader.next()));
}

void ConsoleWorkerWireTest::mixedCreateRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const MixedCreate request{25, 9, QStringLiteral("Virtual-krdp-added-test"), QSize(960, 540), 1,
        QPoint(2560, 100), {{MixedOperation::Kind::Resize, QStringLiteral("Virtual-0"), {}, QSize(1600, 900), 1.25},
            {MixedOperation::Kind::Primary, QStringLiteral("Virtual-krdp-added-test"), {}, {}, 1}}};
    const MixedCreateResult answer{25, 9, QStringLiteral("capture mismatch")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(mixedCreate(*first), std::optional<MixedCreate>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!mixedCreate(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(mixedCreateResult(*second), std::optional<MixedCreateResult>(answer));
    auto bad = request;
    bad.newOutput = QStringLiteral("../Virtual-krdp-added-test");
    reader.feed(frame(bad));
    QVERIFY(!mixedCreate(*reader.next()));
    bad = request;
    bad.changes[0].pixels = QSize(1601, 900);
    reader.feed(frame(bad));
    QVERIFY(!mixedCreate(*reader.next()));
    bad = request;
    bad.changes.clear();
    reader.feed(frame(bad));
    QVERIFY(!mixedCreate(*reader.next()));
}

void ConsoleWorkerWireTest::readOnlyTopologyRecordIsBounded()
{
    const Topology expected{{{QStringLiteral("DP-1"), QSize(2560, 1440), QRect(0, 0, 2560, 1440), 1.0, true, 1},
        {QStringLiteral("HDMI-A-1"), QSize(1600, 900), QRect(2560, 100, 1280, 720), 1.25, false, 3}}};
    Deframer reader;
    reader.feed(frame(expected) + frame(Topology{}));
    auto record = reader.next();
    QVERIFY(record);
    QCOMPARE(topology(*record), std::optional<Topology>(expected));
    auto truncated = *record;
    truncated.payload.chop(1);
    QVERIFY(!topology(truncated));
    auto duplicate = expected;
    duplicate.outputs[1].name = duplicate.outputs[0].name;
    reader.feed(frame(duplicate));
    record = reader.next();
    QVERIFY(record);
    QVERIFY(topology(*record));
    QCOMPARE(topology(*record)->outputs.size(), 0); // Explicit invalidation.
    record = reader.next();
    QVERIFY(record);
    QVERIFY(!topology(*record));
    auto invalidPriority = expected;
    invalidPriority.outputs[1].priority = 1;
    reader.feed(frame(invalidPriority));
    QVERIFY(!topology(*reader.next()));
    invalidPriority.outputs[1].priority = 0;
    reader.feed(frame(invalidPriority));
    QVERIFY(!topology(*reader.next()));
    invalidPriority.outputs[1].priority = 2;
    invalidPriority.outputs[1].primary = true;
    reader.feed(frame(invalidPriority));
    QVERIFY(!topology(*reader.next()));
    reader.feed(frame(Kind::TopologyQuery));
    record = reader.next();
    QVERIFY(record);
    QCOMPARE(record->kind, Kind::TopologyQuery);
    QVERIFY(record->payload.isEmpty());
    auto owned = expected;
    owned.outputs[1].physical = false;
    reader.feed(frame(owned));
    record = reader.next();
    QVERIFY(record);
    QCOMPARE(topology(*record), std::optional<Topology>(owned));
}

void ConsoleWorkerWireTest::removeVirtualRecordsRequireOwnedName()
{
    Deframer reader;
    const RemoveVirtual request{11, 9, QStringLiteral("Virtual-krdp-added-abcdef")};
    const RemoveVirtualResult answer{11, 9, QStringLiteral("capture failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(removeVirtual(*first), std::optional<RemoveVirtual>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!removeVirtual(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(removeVirtualResult(*second), std::optional<RemoveVirtualResult>(answer));
    for (const auto &bad : {RemoveVirtual{0, 9, request.output}, RemoveVirtual{11, 0, request.output},
                            RemoveVirtual{11, 9, QStringLiteral("Virtual-0")},
                            RemoveVirtual{11, 9, QStringLiteral("Virtual-krdp-added-../bad")}}) {
        reader.feed(frame(bad));
        const auto record = reader.next();
        QVERIFY(record);
        QVERIFY(!removeVirtual(*record));
    }
}

void ConsoleWorkerWireTest::addVirtualRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const AddVirtual request{7, 9, QStringLiteral("Virtual-krdp-new"), QSize(960, 540), 1.25, QPoint(2560, 100)};
    const AddVirtualResult answer{7, 9, QStringLiteral("capture failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(addVirtual(*first), std::optional<AddVirtual>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!addVirtual(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(addVirtualResult(*second), std::optional<AddVirtualResult>(answer));
    for (const auto &invalid : {AddVirtual{0, 9, request.output, request.pixels, 1, request.globalLogical},
                                AddVirtual{7, 9, QStringLiteral("DP-1"), request.pixels, 1, request.globalLogical},
                                AddVirtual{7, 9, QStringLiteral("Virtual-../bad"), request.pixels, 1, request.globalLogical},
                                AddVirtual{7, 9, request.output, QSize(8192, 540), 1, request.globalLogical},
                                AddVirtual{7, 9, request.output, request.pixels, 0.5, request.globalLogical},
                                AddVirtual{7, 9, request.output, request.pixels, 1, QPoint(-32769, 0)}}) {
        reader.feed(frame(invalid));
        const auto bad = reader.next();
        QVERIFY(bad);
        QVERIFY(!addVirtual(*bad));
    }
}

void ConsoleWorkerWireTest::positionRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const Position request{7, 9, QStringLiteral("Virtual-1"), QPoint(1280, 100)};
    const PositionResult answer{7, 9, QStringLiteral("capture failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(position(*first), std::optional<Position>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!position(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(positionResult(*second), std::optional<PositionResult>(answer));
    Position invalid = request;
    invalid.globalLogical.setX(-32769);
    reader.feed(frame(invalid));
    const auto bad = reader.next();
    QVERIFY(bad);
    QVERIFY(!position(*bad));
}

void ConsoleWorkerWireTest::positionBatchRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const PositionBatch request{7, 9, {{QStringLiteral("Virtual-0"), QPoint(1280, 0)},
        {QStringLiteral("Virtual-1"), QPoint(0, 0)}}};
    const PositionBatchResult answer{7, 9, QStringLiteral("capture failed")};
    reader.feed(frame(request) + frame(answer));
    const auto first = reader.next();
    QVERIFY(first);
    QCOMPARE(positionBatch(*first), std::optional<PositionBatch>(request));
    auto truncated = *first;
    truncated.payload.chop(1);
    QVERIFY(!positionBatch(truncated));
    const auto second = reader.next();
    QVERIFY(second);
    QCOMPARE(positionBatchResult(*second), std::optional<PositionBatchResult>(answer));
    auto duplicate = request;
    duplicate.targets[1].output = duplicate.targets[0].output;
    reader.feed(frame(duplicate));
    const auto bad = reader.next();
    QVERIFY(bad);
    QVERIFY(!positionBatch(*bad));
    auto invalid = request;
    invalid.targets[0].globalLogical.setX(-32769);
    reader.feed(frame(invalid));
    const auto outOfBounds = reader.next();
    QVERIFY(outOfBounds);
    QVERIFY(!positionBatch(*outOfBounds));
    invalid = request;
    invalid.targets.removeLast();
    reader.feed(frame(invalid));
    const auto tooFew = reader.next();
    QVERIFY(tooFew);
    QVERIFY(!positionBatch(*tooFew));
}

void ConsoleWorkerWireTest::microphoneRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const MicrophonePolicy policy{5, 17, true};
    const MicrophoneAudio audio{5, 17, QByteArray(3840, 'x')};
    const MicrophoneResult result{5, 17, QStringLiteral("source unavailable")};
    reader.feed(frame(policy) + frame(audio) + frame(result));
    auto record = reader.next();
    QVERIFY(record);
    QCOMPARE(microphonePolicy(*record), std::optional<MicrophonePolicy>(policy));
    auto invalid = *record;
    invalid.payload[16] = 2;
    QVERIFY(!microphonePolicy(invalid));
    invalid.payload.chop(1);
    QVERIFY(!microphonePolicy(invalid));
    record = reader.next();
    QVERIFY(record);
    QCOMPARE(microphoneAudio(*record), std::optional<MicrophoneAudio>(audio));
    invalid = *record;
    invalid.payload.append('x');
    QVERIFY(!microphoneAudio(invalid));
    record = reader.next();
    QVERIFY(record);
    QCOMPARE(microphoneResult(*record), std::optional<MicrophoneResult>(result));
    for (const auto &bad : {MicrophoneAudio{0, 17, "1234"}, MicrophoneAudio{5, 0, "1234"},
                            MicrophoneAudio{5, 17, {}}, MicrophoneAudio{5, 17, "123"},
                            MicrophoneAudio{5, 17, QByteArray(3844, 'x')}}) {
        reader.feed(frame(bad));
        record = reader.next();
        QVERIFY(record);
        QVERIFY(!microphoneAudio(*record));
    }
}

void ConsoleWorkerWireTest::cameraRecordsAreBoundedAndCorrelated()
{
    Deframer reader;
    const CameraPolicy policy{5, 17, true, QStringLiteral("/dev/v4l/by-id/remote-camera")};
    const CameraFormat format{5, 17, 1920, 1080, 30};
    const CameraFrame sample{5, 17, QByteArray::fromHex("ffd8ffe00010ffd9")};
    const CameraResult result{5, 17, {}};
    const CameraDemand demand{5, 17, true, true};
    reader.feed(frame(policy) + frame(format) + frame(sample) + frame(result) + frame(demand));
    QCOMPARE(cameraPolicy(*reader.next()), std::optional(policy));
    QCOMPARE(cameraFormat(*reader.next()), std::optional(format));
    QCOMPARE(cameraFrame(*reader.next()), std::optional(sample));
    QCOMPARE(cameraResult(*reader.next()), std::optional(result));
    QCOMPARE(cameraDemand(*reader.next()), std::optional(demand));

    const auto rejected = [](const auto &bad, auto parse) {
        Deframer d;
        d.feed(frame(bad));
        const auto record = d.next();
        return record && !parse(*record);
    };
    QVERIFY(rejected(CameraPolicy{0, 17, true, {}}, cameraPolicy));
    QVERIFY(rejected(CameraPolicy{5, 17, true, QStringLiteral("relative/path")}, cameraPolicy));
    QVERIFY(rejected(CameraFormat{5, 17, 0, 1080, 30}, cameraFormat));
    QVERIFY(rejected(CameraFormat{5, 17, 1920, 1080, 121}, cameraFormat));
    QVERIFY(rejected(CameraFrame{5, 17, "not a JPEG"}, cameraFrame));
    QVERIFY(rejected(CameraFrame{5, 17, QByteArray(MaxCameraJpegBytes + 1, 'x')}, cameraFrame));
    QVERIFY(rejected(CameraResult{5, 0, {}}, cameraResult));
    QVERIFY(rejected(CameraDemand{0, 17, true, false}, cameraDemand));
}

void ConsoleWorkerWireTest::videoQualityIsBoundedAndGenerationScoped()
{
    Deframer reader;
    const VideoQuality request{42, 60};
    reader.feed(frame(request));
    const auto record = reader.next();
    QVERIFY(record);
    QCOMPARE(videoQuality(*record), std::optional<VideoQuality>(request));
    QVERIFY(mayApplyQuality(request, {42, true}));
    QVERIFY(!mayApplyQuality(request, {41, true}));
    QVERIFY(!mayApplyQuality(request, {42, false}));
    QVERIFY(!mayApplyQuality({0, 60}, {0, true}));
    const VideoQuality minimum{42, 0};
    reader.feed(frame(minimum));
    const auto minimumRecord = reader.next();
    QVERIFY(minimumRecord);
    QCOMPARE(videoQuality(*minimumRecord), std::optional<VideoQuality>(minimum));
    QVERIFY(mayApplyQuality(minimum, {42, true}));
    auto invalid = *record;
    invalid.payload.chop(1);
    QVERIFY(!videoQuality(invalid));
    invalid = *record;
    invalid.payload.append('x');
    QVERIFY(!videoQuality(invalid));
    for (const auto bad : {VideoQuality{0, 60}, VideoQuality{42, 101}}) {
        reader.feed(frame(bad));
        const auto malformed = reader.next();
        QVERIFY(malformed);
        QVERIFY(!videoQuality(*malformed));
        QVERIFY(!mayApplyQuality(bad, {42, true}));
    }
}

void ConsoleWorkerWireTest::roundTripsResizeAndRejectsMalformedRequests()
{
    const Resize request{17, 4, QStringLiteral("DP-3"), QSize(1280, 720), 1.25};
    Deframer reader;
    reader.feed(frame(request) + frame(ResizeResult{17, 4, QStringLiteral("unsupported mode")}));
    const auto record = reader.next();
    QVERIFY(record);
    QCOMPARE(resize(*record), std::optional<Resize>(request));
    const auto result = reader.next();
    QVERIFY(result);
    QCOMPARE(resizeResult(*result), std::optional<ResizeResult>({17, 4, QStringLiteral("unsupported mode")}));
    auto truncated = *record;
    truncated.payload.chop(1);
    QVERIFY(!resize(truncated));
    QVERIFY(!resize(*result));
    for (const auto &invalid : {Resize{0, 4, QStringLiteral("DP-3"), QSize(1280, 720), 1},
                               Resize{17, 0, QStringLiteral("DP-3"), QSize(1280, 720), 1},
                               Resize{17, 4, QStringLiteral("DP-3"), QSize(8192, 4320), 1},
                               Resize{17, 4, QStringLiteral("DP-3"), QSize(1280, 720), qQNaN()}}) {
        reader.feed(frame(invalid));
        const auto bad = reader.next();
        QVERIFY(bad);
        QVERIFY(!resize(*bad));
    }
}

void ConsoleWorkerWireTest::deframesSplitAndCoalescedRecords()
{
    const QByteArray first = frame(Kind::Hello, "greeter");
    const QByteArray second = frame(Kind::Ready, "ok");
    Deframer deframer;
    deframer.feed(first.left(3));
    QVERIFY(!deframer.next());
    deframer.feed(first.mid(3) + second);
    QCOMPARE(deframer.next(), std::optional<Record>(Record{Kind::Hello, "greeter"}));
    QCOMPARE(deframer.next(), std::optional<Record>(Record{Kind::Ready, "ok"}));
}

void ConsoleWorkerWireTest::roundTripsEncodedFrame()
{
    VideoFrame sent;
    sent.size = QSize(1920, 1080);
    sent.data = "main";
    sent.aux = "aux";
    sent.isKeyFrame = true;
    sent.monitorIndex = 1; // Must index `monitors` (AUD-C-10 bounds check).
    sent.monitors = {{QRect(0, 0, 1920, 1080), true}, {QRect(1920, 0, 1920, 1080), false}};
    Deframer deframer;
    deframer.feed(frame(sent));
    const auto record = deframer.next();
    QVERIFY(record);
    const auto received = videoFrame(*record);
    QVERIFY(received);
    QCOMPARE(received->size, sent.size);
    QCOMPARE(received->data, sent.data);
    QCOMPARE(received->aux, sent.aux);
    QCOMPARE(received->isKeyFrame, sent.isKeyFrame);
    QCOMPARE(received->monitorIndex, sent.monitorIndex);
    QCOMPARE(received->monitors, sent.monitors);
    QVERIFY(!received->codec); // unknown stays unknown
    // AUD-FIX7 (wire v2): the producing codec travels with the frame.
    sent.codec = VideoCodec::Hevc;
    deframer.feed(frame(sent));
    const auto hevc = deframer.next();
    QVERIFY(hevc);
    QCOMPARE(videoFrame(*hevc)->codec, std::optional<VideoCodec>(VideoCodec::Hevc));
    Record bad = *hevc;
    bad.payload[bad.payload.size() - 1] = char(MaxWireCodec + 1);
    QVERIFY(!videoFrame(bad));
}

void ConsoleWorkerWireTest::displayPolicyCarriesConnected()
{
    Deframer deframer;
    DisplayPolicy sent;
    sent.revision = 7;
    sent.active = false;
    sent.wakeEnabled = false;
    sent.connected = true;
    deframer.feed(frame(sent));
    const auto record = deframer.next();
    QVERIFY(record);
    const auto received = displayPolicy(*record);
    QVERIFY(received);
    QVERIFY(received->connected);
    QVERIFY(!received->active);
    // an active viewer is always connected, even if the sender forgot to say so
    DisplayPolicy active;
    active.revision = 8;
    active.active = true;
    active.wakeEnabled = true;
    deframer.feed(frame(active));
    const auto second = deframer.next();
    QVERIFY(second);
    QVERIFY(displayPolicy(*second)->connected);
    // a record of the old length (10 bytes) is refused
    Record old = *record;
    old.payload.chop(1);
    QVERIFY(!displayPolicy(old));
    // a connected byte above 1 is refused
    Record bad = *record;
    bad.payload[bad.payload.size() - 1] = char(2);
    QVERIFY(!displayPolicy(bad));
}

void ConsoleWorkerWireTest::encoderRecordsRoundTripAndAreBounded()
{
    QCOMPARE(ProtocolVersion, quint16(25));
    Deframer deframer;
    EncoderCaps caps;
    caps.encoders.avc = {true, true, true};
    caps.encoders.hevc = {true, false, false};
    caps.encoders.av1 = {false, true, false};
    caps.avc444Hardware = true;
    caps.renderNode = QStringLiteral("/dev/dri/renderD128");
    // AV1-Q (wire v5): the AV1 tile count travels with the settings.
    EncoderConfig config{7, VideoCodec::Av1, CodecPolicy::EncoderSettings{false, CodecPolicy::Preset::Fastest, 4500, 30, 8}, 30};
    EncoderConfig plain{8, VideoCodec::Avc420, std::nullopt, 17};
    plain.statsWanted = true; // STATS-S6
    plain.chroma = {200, 350, 1200};
    plain.chromaEnabled = false;
    const EncoderReport report{EncoderReport::Event::Backend, VideoCodec::Hevc, true};
    const EncoderReport unavailable{EncoderReport::Event::Unavailable, VideoCodec::Av1, false};
    const EncoderReport chroma{EncoderReport::Event::ChromaCapability, VideoCodec::Avc444v2, false, true};
    deframer.feed(frame(caps) + frame(config) + frame(plain) + frame(report) + frame(unavailable) + frame(chroma) + frame(EncoderLoad{123456789}));
    QCOMPARE(encoderCaps(*deframer.next()), std::optional(caps));
    QCOMPARE(encoderConfig(*deframer.next()), std::optional(config));
    QCOMPARE(encoderConfig(*deframer.next()), std::optional(plain));
    QCOMPARE(encoderReport(*deframer.next()), std::optional(report));
    QCOMPARE(encoderReport(*deframer.next()), std::optional(unavailable));
    QCOMPARE(encoderReport(*deframer.next()), std::optional(chroma));
    const auto load = deframer.next();
    QCOMPARE(encoderLoad(*load), std::optional(EncoderLoad{123456789}));
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 0);

    // Bounds: no generation, no frame rate, an unknown codec or preset, a negative CPU time.
    const auto rejected = [](const QByteArray &bytes) {
        Deframer d;
        d.feed(bytes);
        const auto record = d.next();
        return record && !encoderConfig(*record) && !encoderReport(*record) && !encoderLoad(*record);
    };
    QVERIFY(rejected(frame(EncoderConfig{0, VideoCodec::Hevc, std::nullopt, 30})));
    QVERIFY(rejected(frame(EncoderConfig{1, VideoCodec::Hevc, std::nullopt, 0})));
    QVERIFY(rejected(frame(EncoderConfig{1, VideoCodec::Hevc, CodecPolicy::EncoderSettings{false, CodecPolicy::Preset(9), 0, 0}, 30})));
    {
        // AV1-Q: a tile count above AV1's 64 is refused.
        Deframer tiles;
        tiles.feed(frame(EncoderConfig{1, VideoCodec::Av1, CodecPolicy::EncoderSettings{true, CodecPolicy::Preset::Efficient, 0, 0, 16}, 30}));
        auto tooManyTiles = tiles.next(); QVERIFY(tooManyTiles);
        QVERIFY(encoderConfig(*tooManyTiles));
        // Offset from the start of EncoderConfig, independent of appended
        // policy fields. Assert the intended field before corrupting it.
        QCOMPARE(quint8(tooManyTiles->payload[25]), quint8(16));
        tooManyTiles->payload[25] = char(65);
        QVERIFY(!encoderConfig(*tooManyTiles));
    }
    QVERIFY(rejected(frame(EncoderLoad{-1})));
    auto badCodec = frame(report);
    badCodec[badCodec.size() - 3] = char(0); // codec "none"
    QVERIFY(rejected(badCodec));
    plain.chroma = {400, 200, 1200};
    QVERIFY(rejected(frame(plain)));
    plain.chroma = {16, 16, 5001};
    QVERIFY(rejected(frame(plain)));
    Record oversized{Kind::EncoderCaps, QByteArray(5000, '\0')};
    QVERIFY(!encoderCaps(oversized));
}

void ConsoleWorkerWireTest::captureSelectionAndWireBounds()
{
    using Policy = KRdp::MonitorCapturePolicy;
    for (const auto mode : {Policy::Mode::Multi, Policy::Mode::Workspace, Policy::Mode::Primary, Policy::Mode::Specific}) {
        EncoderConfig config;
        config.generation = 42;
        config.capture = {mode, 1};
        Deframer d; d.feed(frame(config));
        QCOMPARE(encoderConfig(*d.next()), std::optional(config));
        auto selection = config.capture.select(3, 2);
        QVERIFY(selection);
        if (mode == Policy::Mode::Workspace) { QVERIFY(selection->workspace); QVERIFY(selection->indices.isEmpty()); }
        else if (mode == Policy::Mode::Primary) QCOMPARE(selection->indices, QVector<int>{2});
        else if (mode == Policy::Mode::Specific) QCOMPARE(selection->indices, QVector<int>{1});
        else QCOMPARE(selection->indices, (QVector<int>{0, 1, 2}));
    }
    EncoderConfig invalid; invalid.generation = 1;
    for (const auto bad : {Policy{Policy::Mode(255), 0}, Policy{Policy::Mode::Specific, -1}, Policy{Policy::Mode::Specific, 65536}}) {
        invalid.capture = bad;
        Deframer d; d.feed(frame(invalid)); QVERIFY(!encoderConfig(*d.next()));
    }
    Topology projected{{{QStringLiteral("DP-2"), QSize(1280, 720), QRect(1280, 0, 1280, 720), 1, true, 1, true}}, false};
    Deframer projection; projection.feed(frame(projected));
    const auto record = projection.next(); QVERIFY(record);
    QCOMPARE(topology(*record), std::optional(projected));
    auto badProjection = *record; badProjection.payload[badProjection.payload.size() - 1] = char(2);
    QVERIFY(!topology(badProjection));
    badProjection = *record; badProjection.payload.chop(1); QVERIFY(!topology(badProjection));
    const Policy missing{Policy::Mode::Specific, 2};
    QVERIFY(!missing.select(2, 0)); // Never fall back to exposing the whole workspace.
    QVERIFY(!Policy{}.select(0, 0));
    QVERIFY(!Policy{}.select(17, 0));
    QVERIFY(!Policy{}.select(2, -1));
    QCOMPARE(Policy::parse(QStringLiteral("primary")), std::optional(Policy{Policy::Mode::Primary, 0}));
    QVERIFY(!Policy::parse(QStringLiteral("virtual"))); // Separate output lease lifecycle remains T06.
}

void ConsoleWorkerWireTest::consoleVirtualPolicyTupleIsBounded()
{
    EncoderConfig config; config.generation = 42;
    config.consoleVirtual = *ConsoleVirtualOutputPolicy::parse(true, QStringLiteral("extend"), QStringLiteral("physical"),
        QSize(1600, 900), {QSize(3200, 1080), {{QRect(0, 0, 1280, 720), false}, {QRect(1280, 0, 1920, 1080), true}}});
    Deframer d; d.feed(frame(config));
    const auto record = d.next(); QVERIFY(record);
    QCOMPARE(encoderConfig(*record), std::optional(config));
    const auto rejected = [](const Record &record) { return !encoderConfig(record); };
    auto bad = *record; bad.payload.chop(1); QVERIFY(rejected(bad));
    bad = *record; bad.payload.append('x'); QVERIFY(rejected(bad));
    const auto mappedTail = 4 + 4; // Wire 14: two empty counts (monitors, mapping) end every non-mapped policy.
    bad = *record; bad.payload[bad.payload.size() - mappedTail - 1] = char(2); QVERIFY(rejected(bad)); // Strict primary Boolean.
    const auto policyOffset = record->payload.size() - (3 + 8 + 8 + 4 + 17 * 2 + mappedTail);
    for (int offset = 0; offset < 3; ++offset) {
        bad = *record; bad.payload[policyOffset + offset] = char(255); QVERIFY(rejected(bad));
    }
    bad = *record; bad.payload[policyOffset + 3 + 8 + 8 + 3] = char(17); QVERIFY(rejected(bad)); // Bounded before allocation.
    bad = *record; bad.payload[bad.payload.size() - 5] = char(17); QVERIFY(rejected(bad)); // Mapped monitor count.
    bad = *record; bad.payload[bad.payload.size() - 1] = char(17); QVERIFY(rejected(bad)); // Mapping entry count.
    for (int field = 0; field < 7; ++field) {
        auto invalid = config;
        switch (field) {
        case 0: invalid.consoleVirtual.fallback = QSize(1919, 1080); break;
        case 1: invalid.consoleVirtual.client.monitors[1].primary = false; break;
        case 2: invalid.consoleVirtual.client.monitors[1].geometry.moveTo(100, 0); break;
        case 3: invalid.consoleVirtual.client.monitors[0].geometry.setWidth(4097); break;
        case 4: invalid.consoleVirtual.client.desktopSize = QSize(0, 0); break;
        case 5: invalid.consoleVirtual.client.monitors[1].geometry.moveTo(-32768, 0); break;
        case 6: invalid.capture = {MonitorCapturePolicy::Mode::Specific, 1}; break;
        }
        d.feed(frame(invalid)); const auto invalidRecord = d.next(); QVERIFY(invalidRecord); QVERIFY(rejected(*invalidRecord));
    }
    config.consoleVirtual.enabled = false;
    d.feed(frame(config)); QCOMPARE(encoderConfig(*d.next()), std::optional(config));
}

// OPT-060 M-2: wire 14 carries Layout::Mapped, the client monitors and the host-screen -> monitor mapping.
void ConsoleWorkerWireTest::consoleVirtualMappedPolicyRoundTripsAndIsStrict()
{
    using P = ConsoleVirtualOutputPolicy;
    EncoderConfig config; config.generation = 43;
    auto policy = *P::parse(true, QStringLiteral("replace"), QStringLiteral("client"), QSize(1920, 1080), {});
    policy.layout = P::Layout::Mapped;
    policy.mappedMonitors = {{QStringLiteral("eDP-1"), QRect(0, 0, 1920, 1080), 125, true},
                             {QStringLiteral("DP-3 \u00e9"), QRect(1536, -20, 1536, 864), 100, false}};
    policy.mapping = {{QStringLiteral("DP-1"), QStringLiteral("DP-3 \u00e9")}, {QStringLiteral("HDMI-A-1"), QStringLiteral("eDP-1")}};
    QVERIFY(policy.isValid());
    config.consoleVirtual = policy;
    Deframer d; d.feed(frame(config));
    const auto record = d.next(); QVERIFY(record);
    const auto decoded = encoderConfig(*record);
    QCOMPARE(decoded, std::optional(config));
    QCOMPARE(decoded->consoleVirtual.layout, P::Layout::Mapped);
    QCOMPARE(decoded->consoleVirtual.mappedMonitors[0].scalePercent, 125);
    QCOMPARE(decoded->consoleVirtual.mapping[1].host, QStringLiteral("HDMI-A-1"));
    // An empty mapping (the default rule) and a single monitor round-trip too.
    auto lone = config;
    lone.consoleVirtual.mappedMonitors.resize(1);
    lone.consoleVirtual.mapping.clear();
    d.feed(frame(lone)); QCOMPARE(encoderConfig(*d.next()), std::optional(lone));
    // Rejected: truncated, trailing byte, and semantically invalid tuples (the decoder revalidates the whole policy).
    const auto rejected = [](const Record &r) { return !encoderConfig(r); };
    auto bad = *record; bad.payload.chop(1); QVERIFY(rejected(bad));
    bad = *record; bad.payload.append('x'); QVERIFY(rejected(bad));
    for (int field = 0; field < 9; ++field) {
        auto invalid = config;
        auto &v = invalid.consoleVirtual;
        switch (field) {
        case 0: v.mappedMonitors[1].primary = true; break;
        case 1: v.mappedMonitors[0].scalePercent = 112; break;
        case 2: v.mappedMonitors[0].scalePercent = 500; break;
        case 3: v.mapping[0].monitor = QStringLiteral("unknown"); break;
        case 4: v.mapping[1].host = v.mapping[0].host; break;
        case 5: v.mappedMonitors.clear(); v.mapping.clear(); break; // Mapped needs at least one monitor.
        case 6: v.layout = P::Layout::Client; break;               // Mapped data on another layout.
        case 7: v.mappedMonitors[1].geometry.setWidth(639); break;
        case 8: v.mappedMonitors[1].id.clear(); break;
        }
        d.feed(frame(invalid)); const auto invalidRecord = d.next(); QVERIFY(invalidRecord); QVERIFY(rejected(*invalidRecord));
    }
    // A layout value past Mapped is not a layout.
    auto unknownLayout = config; unknownLayout.consoleVirtual.layout = P::Layout(4);
    d.feed(frame(unknownLayout)); QVERIFY(rejected(*d.next()));
    // Version mismatch: a wire-13 frame (and a future one) is refused as a whole, never partly decoded.
    for (const int delta : {-1, 1}) {
        QByteArray stale = frame(config);
        // Frame = u32 length, u16 version, u8 kind, payload (see frame()); rewrite the version in place.
        stale[4] = char(((ProtocolVersion + delta) >> 8) & 0xff);
        stale[5] = char((ProtocolVersion + delta) & 0xff);
        Deframer old; old.feed(stale);
        QVERIFY(!old.next());
        QCOMPARE(old.takeInvalidCount(), 1);
    }
}

void ConsoleWorkerWireTest::chromaCostsRoundTripAndAreBounded()
{
    ChromaTiming cost{7, VideoCodec::Avc444v2, 1, {}};
    auto &r = cost.timing;
    r.frames = 33; r.auxSent = 9; r.auxSkippedMotion = 24;
    r.auxRestRefresh = 2; r.auxMaxGap = 3; r.rewriteFailures = 1;
    r.splitVariant = QStringLiteral("avx512");
    r.downloadMin = 1; r.downloadAvg = 2; r.downloadMax = 3;
    r.splitMin = 4; r.splitAvg = 5; r.splitMax = 6;
    r.uploadMin = 7; r.uploadAvg = 8; r.uploadMax = 9;
    r.encodeMainMin = 1000; r.encodeMainAvg = 2000; r.encodeMainMax = 3000;
    r.encodeAuxMin = 1100; r.encodeAuxAvg = 2200; r.encodeAuxMax = 3300;
    Deframer d; d.feed(frame(cost)); const auto record = d.next(); QVERIFY(record);
    QCOMPARE(chromaTiming(*record), std::optional(cost));
    QVERIFY(cost.timing.costSummary().contains(QStringLiteral("aux max-gap 3")));
    QVERIFY(cost.timing.costSummary().contains(QStringLiteral("min download 1 split 4 upload 7 main 1000 aux 1100")));
    auto malformed = *record;
    malformed.payload.chop(1); QVERIFY(!chromaTiming(malformed));
    malformed = *record; malformed.payload.append('x'); QVERIFY(!chromaTiming(malformed));
    malformed = *record; malformed.payload = QByteArray(257, 'x'); QVERIFY(!chromaTiming(malformed));
    const auto rejected = [](const ChromaTiming &cost) {
        Deframer d; d.feed(frame(cost)); const auto record = d.next();
        return record && !chromaTiming(*record);
    };
    for (int mode = 0; mode < 11; ++mode) {
        auto invalid = cost;
        switch (mode) {
        case 0: invalid.generation = 0; break;
        case 1: invalid.codec = VideoCodec::Avc420; break;
        case 2: invalid.monitorIndex = -1; break;
        case 3: invalid.monitorIndex = 16; break;
        case 4: invalid.timing.auxMaxGap = -1; break;
        case 5: invalid.timing.frames = 100001; break;
        case 6: invalid.timing.splitVariant = QStringLiteral("avx512\nspoofed log"); break;
        case 7: invalid.timing.splitVariant = QString(33, QLatin1Char('a')); break;
        case 8: invalid.timing.encodeMainAvg = 4000; break;
        case 9: invalid.timing.encodeAuxMin = -1; break;
        case 10: invalid.timing.downloadMax = MaxChromaTimingUs + 1; break;
        }
        QVERIFY(rejected(invalid));
    }
    // The encoder can report an auxiliary-only at-rest refresh with no main frames.
    cost.codec = VideoCodec::Avc444; cost.timing.frames = 0;
    cost.timing.auxSent = 0; cost.timing.auxRestRefresh = 2;
    d.feed(frame(cost)); QCOMPARE(chromaTiming(*d.next()), std::optional(cost));
    cost.timing.encodeMainMax = 30000000; // External AI workloads may stall the GPU beyond10s.
    d.feed(frame(cost)); QCOMPARE(chromaTiming(*d.next()), std::optional(cost));
}

void ConsoleWorkerWireTest::encoderStatsRoundTripAndAreBounded()
{
    // STATS-S6: worker -> broker, 1 Hz, while EncoderConfig::statsWanted.
    Deframer deframer;
    const EncoderStats hardware{1003, 30, 2, -1};
    const EncoderStats measured{998, 60, 0, 4200};
    deframer.feed(frame(hardware) + frame(measured));
    const auto first = deframer.next();
    QVERIFY(first);
    QCOMPARE(first->kind, Kind::EncoderStats);
    QCOMPARE(encoderStats(*first), std::optional(hardware));
    QVERIFY(!encoderLoad(*first) && !encoderReport(*first));
    QCOMPARE(encoderStats(*deframer.next()), std::optional(measured));
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 0);
    QCOMPARE(LastKind, Kind::FilePushState);

    const auto rejected = [](const EncoderStats &stats) {
        Deframer d;
        d.feed(frame(stats));
        const auto record = d.next();
        return record && !encoderStats(*record);
    };
    QVERIFY(rejected({0, 30, 0, -1})); // no interval
    QVERIFY(rejected({1000, 10, 11, -1})); // more skipped than encoded
    QVERIFY(rejected({1000, 30, 0, -2})); // encode time below "unknown"
    QVERIFY(rejected({1000, 200000, 0, -1})); // implausible frame count
    auto truncated = *[] {
        Deframer d;
        d.feed(frame(EncoderStats{1000, 30, 0, -1}));
        return d.next();
    }();
    truncated.payload.chop(1);
    QVERIFY(!encoderStats(truncated));
    // EncoderConfig's statsWanted survives the wire both ways.
    EncoderConfig wanted{9, VideoCodec::Hevc, std::nullopt, 30};
    for (const bool on : {true, false}) {
        wanted.statsWanted = on;
        Deframer d;
        d.feed(frame(wanted));
        QCOMPARE(encoderConfig(*d.next())->statsWanted, on);
    }
}

void ConsoleWorkerWireTest::roundTripsNormalizedInput()
{
    const Input sent{Input::Type::Key, QEvent::KeyPress, QPointF(10, 20), Qt::LeftButton, Qt::LeftButton, QPoint(0, 120), 38, 0, QStringLiteral("a")};
    Deframer deframer;
    deframer.feed(frame(sent));
    const auto record = deframer.next();
    QVERIFY(record);
    QCOMPARE(input(*record), std::optional<Input>(sent));
}

void ConsoleWorkerWireTest::roundTripsMediaAndPcm()
{
    Deframer deframer;
    const Media policy{true, true};
    const Audio samples{QByteArray(3528, '\x01')}; // 20 ms of 44.1 kHz stereo S16
    deframer.feed(frame(policy) + frame(samples));
    const auto mediaRecord = deframer.next();
    QVERIFY(mediaRecord);
    QCOMPARE(media(*mediaRecord), std::optional<Media>(policy));
    const auto audioRecord = deframer.next();
    QVERIFY(audioRecord);
    QCOMPARE(audio(*audioRecord), std::optional<Audio>(samples));
}

void ConsoleWorkerWireTest::rejectsOversizedRecord()
{
    QByteArray oversized(4, Qt::Uninitialized);
    QDataStream stream(&oversized, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream << quint32(MaxRecordBytes + 1);
    Deframer deframer;
    deframer.feed(oversized);
    QVERIFY(!deframer.next());
    QVERIFY(deframer.overflowed());
}

void ConsoleWorkerWireTest::roundTripsOutputs()
{
    const Outputs sent{{{QStringLiteral("DP-1"), QRect(0, 0, 1920, 1080), 1, true},
                        {QStringLiteral("HDMI-A-1"), QRect(1920, 0, 1280, 720), 1.5, false}}, QPoint(-1920, -100)};
    Deframer deframer;
    deframer.feed(frame(sent));
    const auto record = deframer.next();
    QVERIFY(record);
    QCOMPARE(outputs(*record), std::optional<Outputs>(sent));
    Record truncated = *record;
    truncated.payload.chop(1);
    QVERIFY(!outputs(truncated));
    auto invalidOrigin = sent;
    invalidOrigin.compositorOrigin = QPoint(-32769, 0);
    deframer.feed(frame(invalidOrigin));
    const auto bad = deframer.next();
    QVERIFY(bad);
    QVERIFY(!outputs(*bad));
}

void ConsoleWorkerWireTest::rejectsInvalidOutputs()
{
    const auto rejected = [](const Outputs &value) {
        Deframer deframer;
        deframer.feed(frame(value));
        const auto record = deframer.next();
        return record && !outputs(*record);
    };
    QVERIFY(rejected({}));
    Outputs value{{{QStringLiteral("DP-1"), QRect(0, 0, 1920, 1080), 1, true}}};
    value.monitors.append(value.monitors.first());
    QVERIFY(rejected(value));
    value.monitors.removeLast();
    value.monitors[0].scale = std::numeric_limits<double>::quiet_NaN();
    QVERIFY(rejected(value));
    value.monitors[0].scale = 1;
    value.monitors[0].geometry.setWidth(0);
    QVERIFY(rejected(value));
}

void ConsoleWorkerWireTest::roundTripsControlGeneration()
{
    const ControlState sent{42, true};
    Deframer deframer;
    deframer.feed(frame(sent) + frame(sent, Kind::LocalTakeover));
    const auto control = deframer.next();
    QVERIFY(control);
    QCOMPARE(controlState(*control), std::optional<ControlState>(sent));
    QVERIFY(!controlState(*control, Kind::LocalTakeover));
    const auto takeover = deframer.next();
    QVERIFY(takeover);
    QCOMPARE(controlState(*takeover, Kind::LocalTakeover), std::optional<ControlState>(sent));
    Record truncated = *takeover;
    truncated.payload.chop(1);
    QVERIFY(!controlState(truncated, Kind::LocalTakeover));
    // Wire 15 (OPT-060 M-8): the worker's "a host screen was added, the host's screens are back" record.
    deframer.feed(frame(sent, Kind::HostScreensChanged));
    const auto changed = deframer.next();
    QVERIFY(changed);
    QCOMPARE(controlState(*changed, Kind::HostScreensChanged), std::optional<ControlState>(sent));
    QVERIFY(!controlState(*changed, Kind::LocalTakeover)); // never mistaken for a takeover
}


// OPT-067 (wire 16): the six clipboard records.
void ConsoleWorkerWireTest::clipboardRecordsRoundTripAndAreBounded()
{
    QCOMPARE(ProtocolVersion, quint16(25));
    QCOMPARE(int(LastKind), int(Kind::FilePushState));
    const ClipboardPolicy policy{7, 42, true, false, true, false};
    const ClipboardOffer offer{3, 1};
    const ClipboardRequest request{11, 4096};
    const ClipboardData data{11, 3, ClipboardStatus::Ok, QStringLiteral("héllo\nwörld \U0001F600")};
    const ClipboardSet set{12, 42, QStringLiteral("from the client\nline two")};
    const ClipboardSetResult result{12, ClipboardSetStatus::Written};

    Deframer deframer;
    deframer.feed(frame(policy) + frame(offer) + frame(request) + frame(data) + frame(set) + frame(result));
    const auto policyRecord = deframer.next();
    const auto offerRecord = deframer.next();
    const auto requestRecord = deframer.next();
    const auto dataRecord = deframer.next();
    const auto setRecord = deframer.next();
    const auto resultRecord = deframer.next();
    QVERIFY(policyRecord && offerRecord && requestRecord && dataRecord && setRecord && resultRecord);
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 0);
    QCOMPARE(policyRecord->kind, Kind::ClipboardPolicy);
    QCOMPARE(clipboardPolicy(*policyRecord), std::optional(policy));
    QCOMPARE(clipboardOffer(*offerRecord), std::optional(offer));
    QCOMPARE(clipboardRequest(*requestRecord), std::optional(request));
    QCOMPARE(clipboardData(*dataRecord), std::optional(data));
    QCOMPARE(clipboardSet(*setRecord), std::optional(set));
    QCOMPARE(clipboardSetResult(*resultRecord), std::optional(result));
    // A record is only ever read as its own kind.
    QVERIFY(!clipboardOffer(*policyRecord) && !clipboardPolicy(*offerRecord) && !clipboardData(*setRecord) && !clipboardSet(*dataRecord));

    // Truncation and trailing bytes.
    for (const auto *record : {&*policyRecord, &*offerRecord, &*requestRecord, &*resultRecord}) {
        auto shorter = *record;
        shorter.payload.chop(1);
        auto longer = *record;
        longer.payload.append('x');
        switch (record->kind) {
        case Kind::ClipboardPolicy: QVERIFY(!clipboardPolicy(shorter) && !clipboardPolicy(longer)); break;
        case Kind::ClipboardOffer: QVERIFY(!clipboardOffer(shorter) && !clipboardOffer(longer)); break;
        case Kind::ClipboardRequest: QVERIFY(!clipboardRequest(shorter) && !clipboardRequest(longer)); break;
        default: QVERIFY(!clipboardSetResult(shorter) && !clipboardSetResult(longer)); break;
        }
    }
    auto shortData = *dataRecord;
    shortData.payload.truncate(10);
    QVERIFY(!clipboardData(shortData));
    auto shortSet = *setRecord;
    shortSet.payload.truncate(16);
    QVERIFY(!clipboardSet(shortSet));

    // Policy: revision 0, flag out of range, a greeter that offers its clipboard.
    for (const auto &bad : {ClipboardPolicy{0, 1, true, true, false, false}, ClipboardPolicy{1, 1, true, false, false, true}}) {
        Deframer d;
        d.feed(frame(bad));
        QVERIFY(!clipboardPolicy(*d.next()));
    }
    {
        auto raw = *policyRecord;
        raw.payload[16] = char(2);
        QVERIFY(!clipboardPolicy(raw));
    }
    // A greeter's policy: client to host only is fine.
    {
        Deframer d;
        d.feed(frame(ClipboardPolicy{1, 1, false, true, false, true}));
        QVERIFY(clipboardPolicy(*d.next()));
    }
    // Offer: seq 0 and flag bits beyond the four formats are refused (flags 0 is the wire 23 "cleared" offer, valid with a seq).
    // Request: id 0, 0 bytes, more than the cap.
    for (const auto &bad : {ClipboardOffer{0, 1}, ClipboardOffer{0, 0}, ClipboardOffer{1, 16}, ClipboardOffer{1, 9}}) {
        Deframer d;
        d.feed(frame(bad));
        QVERIFY(!clipboardOffer(*d.next()));
    }
    for (const auto &bad : {ClipboardRequest{0, 10}, ClipboardRequest{1, 0}, ClipboardRequest{1, MaxClipboardBytes + 1}}) {
        Deframer d;
        d.feed(frame(bad));
        QVERIFY(!clipboardRequest(*d.next()));
    }
    // Data: id 0, a status out of range, text that is too large, text on a non-Ok status.
    {
        Deframer d;
        d.feed(frame(ClipboardData{0, 1, ClipboardStatus::Empty, {}}));
        QVERIFY(!clipboardData(*d.next()));
        auto raw = *dataRecord;
        raw.payload[16] = char(LastClipboardStatus + 1);
        QVERIFY(!clipboardData(raw));
        auto huge = *dataRecord;
        huge.payload = huge.payload.left(18) + QByteArray(MaxClipboardBytes + 1, 'a');
        QVERIFY(!clipboardData(huge));
        auto limit = *dataRecord;
        limit.payload = limit.payload.left(18) + QByteArray(MaxClipboardBytes, 'a');
        QVERIFY(clipboardData(limit));
        auto empty = frame(ClipboardData{5, 1, ClipboardStatus::Gone, QStringLiteral("must not travel")});
        Deframer e;
        e.feed(empty);
        const auto goneRecord = e.next();
        QVERIFY(goneRecord);
        const auto gone = clipboardData(*goneRecord);
        QVERIFY(gone);
        QVERIFY(gone->text.isEmpty()); // frame() sends no text unless Ok
        auto smuggled = *goneRecord;
        smuggled.payload.append("secret");
        QVERIFY(!clipboardData(smuggled));
    }
    // Set: id 0, generation 0, too large; an empty text is a valid "clear".
    for (const auto &bad : {ClipboardSet{0, 1, {}}, ClipboardSet{1, 0, {}}}) {
        Deframer d;
        d.feed(frame(bad));
        QVERIFY(!clipboardSet(*d.next()));
    }
    {
        auto huge = *setRecord;
        huge.payload = huge.payload.left(17) + QByteArray(MaxClipboardBytes + 1, 'a');
        QVERIFY(!clipboardSet(huge));
        Deframer d;
        d.feed(frame(ClipboardSet{2, 1, {}}));
        QVERIFY(clipboardSet(*d.next()));
    }
    // Result: id 0 and a status out of range.
    {
        auto raw = *resultRecord;
        raw.payload[8] = char(3);
        QVERIFY(!clipboardSetResult(raw));
        Deframer d;
        d.feed(frame(ClipboardSetResult{0, ClipboardSetStatus::Written}));
        QVERIFY(!clipboardSetResult(*d.next()));
    }
    // The text on the wire is UTF-8, not UTF-16.
    QVERIFY(frame(set).contains(QByteArray("from the client\nline two")));
}

void ConsoleWorkerWireTest::clipboardGatesAreStrict()
{
    const ControlState control{42, true};
    const ClipboardPolicy both{5, 42, true, true, false, false};
    const ClipboardSet set{9, 42, QStringLiteral("text")};
    // A desktop worker writes with a policy that allows it, under the current generation, once per id.
    QVERIFY(mayApplyClipboardSet(set, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, both, 9, true)); // repeated id
    QVERIFY(!mayApplyClipboardSet(set, control, both, 10, true)); // older id
    QVERIFY(!mayApplyClipboardSet({9, 41, set.text}, control, both, 8, true)); // stale generation
    QVERIFY(!mayApplyClipboardSet(set, {42, false}, both, 8, true)); // control inactive
    QVERIFY(!mayApplyClipboardSet(set, {0, true}, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, {5, 41, true, true, false, false}, 8, true)); // policy from another generation
    QVERIFY(!mayApplyClipboardSet(set, control, {5, 42, true, false, false, false}, 8, true)); // client to host denied
    QVERIFY(!mayApplyClipboardSet({9, 42, QString(MaxClipboardBytes + 1, QLatin1Char('a'))}, control, both, 8, true)); // too large
    QVERIFY(mayApplyClipboardSet({9, 42, QString(MaxClipboardBytes, QLatin1Char('a'))}, control, both, 8, true));
    // A greeter worker (not a desktop) needs a greeter policy; a desktop worker refuses one.
    const ClipboardPolicy greeter{6, 42, false, true, false, true};
    QVERIFY(mayApplyClipboardSet(set, control, greeter, 8, false));
    QVERIFY(!mayApplyClipboardSet(set, control, greeter, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, both, 8, false));

    const ClipboardRequest request{20, 1000};
    QVERIFY(mayAnswerClipboardRequest(request, control, both, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, both, 20, true));
    QVERIFY(!mayAnswerClipboardRequest(request, {42, false}, both, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, {43, true}, both, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, {5, 42, false, true, false, false}, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, greeter, 19, false)); // a greeter never answers
    QVERIFY(!mayAnswerClipboardRequest(request, control, both, 19, false));

    QVERIFY(mayOfferClipboard(both, true));
    QVERIFY(!mayOfferClipboard({5, 42, false, true, false, false}, true));
    QVERIFY(!mayOfferClipboard(both, false)); // not a desktop
    QVERIFY(!mayOfferClipboard({5, 42, true, false, false, true}, false));
}

// OPT-072 (wire 19): the clipboard records carry a kind; an image is PNG bytes, bounded separately from text.
void ConsoleWorkerWireTest::clipboardImageRecordsRoundTripAndAreBounded()
{
    const QByteArray png("\x89PNG\r\n\x1a\n-pretend-image-bytes", 30);
    const ClipboardOffer offer{4, ClipboardOfferImage};
    const ClipboardOffer both{5, ClipboardOfferText | ClipboardOfferImage};
    const ClipboardRequest request{21, MaxClipboardImageBytes, ClipboardKind::Image};
    const ClipboardData data{21, 4, ClipboardStatus::Ok, {}, ClipboardKind::Image, png};
    const ClipboardData refused{22, 4, ClipboardStatus::TooLarge, {}, ClipboardKind::Image, {}};
    const ClipboardSet set{23, 42, {}, ClipboardKind::Image, png};

    Deframer deframer;
    deframer.feed(frame(offer) + frame(both) + frame(request) + frame(data) + frame(refused) + frame(set));
    const auto offerRecord = deframer.next();
    const auto bothRecord = deframer.next();
    const auto requestRecord = deframer.next();
    const auto dataRecord = deframer.next();
    const auto refusedRecord = deframer.next();
    const auto setRecord = deframer.next();
    QVERIFY(offerRecord && bothRecord && requestRecord && dataRecord && refusedRecord && setRecord);
    QCOMPARE(deframer.takeInvalidCount(), 0);
    QCOMPARE(clipboardOffer(*offerRecord), std::optional(offer));
    QCOMPARE(clipboardOffer(*bothRecord), std::optional(both));
    QCOMPARE(clipboardRequest(*requestRecord), std::optional(request));
    QCOMPARE(clipboardData(*dataRecord), std::optional(data));
    QCOMPARE(clipboardData(*refusedRecord), std::optional(refused));
    QCOMPARE(clipboardSet(*setRecord), std::optional(set));
    QVERIFY(clipboardData(*dataRecord)->text.isEmpty());

    // A request's limit follows its kind: text stays 1 MiB, an image may ask for 16 MiB, never more.
    for (const auto &bad : {ClipboardRequest{1, MaxClipboardBytes + 1, ClipboardKind::Text}, ClipboardRequest{1, MaxClipboardImageBytes + 1, ClipboardKind::Image},
                            ClipboardRequest{1, 0, ClipboardKind::Image}}) {
        Deframer d;
        d.feed(frame(bad));
        QVERIFY(!clipboardRequest(*d.next()));
    }
    {
        auto raw = *requestRecord;
        raw.payload[12] = char(LastClipboardKind + 1); // unknown kind
        QVERIFY(!clipboardRequest(raw));
        auto shorter = *requestRecord;
        shorter.payload.chop(1);
        QVERIFY(!clipboardRequest(shorter)); // a wire 18 request (12 bytes) is not read
    }
    // Data: unknown kind, an Ok image without bytes, an image over 16 MiB, at 16 MiB, bytes on a non-Ok status,
    // and a text-kind body that is over the text cap even though an image could be that big.
    {
        auto raw = *dataRecord;
        raw.payload[17] = char(3);
        QVERIFY(!clipboardData(raw));
        auto empty = *dataRecord;
        empty.payload = empty.payload.left(18);
        QVERIFY(!clipboardData(empty));
        auto huge = *dataRecord;
        huge.payload = huge.payload.left(18) + QByteArray(MaxClipboardImageBytes + 1, 'a');
        QVERIFY(!clipboardData(huge));
        auto limit = *dataRecord;
        limit.payload = limit.payload.left(18) + QByteArray(MaxClipboardImageBytes, 'a');
        const auto parsed = clipboardData(limit);
        QVERIFY(parsed);
        QCOMPARE(parsed->image.size(), qsizetype(MaxClipboardImageBytes));
        auto smuggled = *refusedRecord;
        smuggled.payload.append("pixels");
        QVERIFY(!clipboardData(smuggled));
        auto textHuge = *dataRecord;
        textHuge.payload[17] = char(0); // kind Text
        textHuge.payload = textHuge.payload.left(18) + QByteArray(MaxClipboardBytes + 1, 'a');
        QVERIFY(!clipboardData(textHuge));
    }
    // Set: an image set has bytes (clearing is a text set), is bounded at 16 MiB, and the kind byte is checked.
    {
        auto raw = *setRecord;
        raw.payload[16] = char(3);
        QVERIFY(!clipboardSet(raw));
        auto empty = *setRecord;
        empty.payload = empty.payload.left(17);
        QVERIFY(!clipboardSet(empty));
        auto huge = *setRecord;
        huge.payload = huge.payload.left(17) + QByteArray(MaxClipboardImageBytes + 1, 'a');
        QVERIFY(!clipboardSet(huge));
        auto limit = *setRecord;
        limit.payload = limit.payload.left(17) + QByteArray(MaxClipboardImageBytes, 'a');
        QVERIFY(clipboardSet(limit));
        auto textHuge = *setRecord;
        textHuge.payload[16] = char(0);
        textHuge.payload = textHuge.payload.left(17) + QByteArray(MaxClipboardBytes + 1, 'a');
        QVERIFY(!clipboardSet(textHuge));
    }
    // The picture is on the wire as raw bytes, not re-encoded.
    QVERIFY(frame(set).contains(png));
}

void ConsoleWorkerWireTest::clipboardImageGatesAreStrict()
{
    const ControlState control{42, true};
    const ClipboardPolicy both{5, 42, true, true, false, false};
    const QByteArray png(1000, 'p');
    const ClipboardSet set{9, 42, {}, ClipboardKind::Image, png};
    // The same gates as text: control, generation, policy direction, greeter/desktop, increasing id.
    QVERIFY(mayApplyClipboardSet(set, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, both, 9, true));
    QVERIFY(!mayApplyClipboardSet({9, 41, {}, ClipboardKind::Image, png}, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, {42, false}, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, {5, 42, true, false, false, false}, 8, true)); // client to host denied
    QVERIFY(!mayApplyClipboardSet(set, control, {6, 42, false, true, false, true}, 8, true)); // greeter policy, desktop worker
    QVERIFY(mayApplyClipboardSet(set, control, {6, 42, false, true, false, true}, 8, false)); // a greeter takes client images
    // Size: empty and over 16 MiB refused, 16 MiB accepted.
    QVERIFY(!mayApplyClipboardSet({9, 42, {}, ClipboardKind::Image, {}}, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet({9, 42, {}, ClipboardKind::Image, QByteArray(MaxClipboardImageBytes + 1, 'a')}, control, both, 8, true));
    QVERIFY(mayApplyClipboardSet({9, 42, {}, ClipboardKind::Image, QByteArray(MaxClipboardImageBytes, 'a')}, control, both, 8, true));
    // Text is still capped at its own limit.
    QVERIFY(!mayApplyClipboardSet({9, 42, QString(MaxClipboardBytes + 1, QLatin1Char('a')), ClipboardKind::Text, {}}, control, both, 8, true));

    // A greeter never answers an image request either, and a request needs the host-to-client direction.
    const ClipboardRequest request{20, 1000, ClipboardKind::Image};
    QVERIFY(mayAnswerClipboardRequest(request, control, both, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, {5, 42, false, true, false, false}, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, {6, 42, false, true, false, true}, 19, false));
}

// OPT-077 (wire 20): HTML records. A Data is the HTML document; a Set is the plain text beside it plus the HTML.
// OPT-077 fix: the Html Set is [u32 text length][text][html]. The text is exactly the sender's (no extra leading character, no
// part of the HTML, no terminator), whatever it starts with, including text and HTML that begin with the same letter.
void ConsoleWorkerWireTest::clipboardRichSetKeepsTheTextExact_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<QByteArray>("html");
    const QByteArray html = "<html><body><!--StartFragment--><p>D</p><!--EndFragment--></body></html>";
    QTest::newRow("three D lines") << QStringLiteral("Dsfsd sdfsd sdfsdf\nDsfsd sdfsd sdfsdf\nDsfsd sdfsd sdfsdf") << html;
    QTest::newRow("one D line, html starts with D") << QStringLiteral("Dsfsd sdfsd sdfsdf") << QByteArray("Dsfsd html that is not a document but is valid UTF-8");
    QTest::newRow("just D") << QStringLiteral("D") << QByteArray("D");
    QTest::newRow("non-ascii") << QStringLiteral("D\u00e4rf \u00fcber \u20ac\n\u65e5\u672c\u8a9e\nD\U0001F600x") << html;
    QTest::newRow("no text") << QString() << html;
    QTest::newRow("trailing newline") << QStringLiteral("Dsfsd\n") << html;
}

void ConsoleWorkerWireTest::clipboardRichSetKeepsTheTextExact()
{
    QFETCH(QString, text);
    QFETCH(QByteArray, html);
    const ClipboardSet set{77, 42, text, ClipboardKind::Html, {}, html};
    const QByteArray bytes = frame(set);
    Deframer deframer;
    deframer.feed(bytes);
    const auto record = deframer.next();
    QVERIFY(record);
    // payload: setId(8) generation(8) kind(1) length(4) text html
    const QByteArray utf8 = text.toUtf8();
    const QByteArray body = record->payload.mid(17);
    QCOMPARE(body.size(), qsizetype(4 + utf8.size() + html.size()));
    QCOMPARE(quint8(body.at(0)), quint8((utf8.size() >> 24) & 0xff));
    QCOMPARE(quint8(body.at(3)), quint8(utf8.size() & 0xff));
    QCOMPARE(body.mid(4, utf8.size()), utf8);
    QCOMPARE(body.mid(4 + utf8.size()), html);
    const auto decoded = clipboardSet(*record);
    QVERIFY(decoded);
    QCOMPARE(decoded->text, text);
    QCOMPARE(decoded->html, html);
}

void ConsoleWorkerWireTest::clipboardHtmlRecordsRoundTripAndAreBounded()
{
    const QByteArray html("<p>caf\xC3\xA9 <b>bold</b></p>");
    const ClipboardOffer offer{6, ClipboardOfferText | ClipboardOfferHtml};
    const ClipboardOffer all{7, ClipboardOfferText | ClipboardOfferImage | ClipboardOfferHtml};
    const ClipboardRequest request{31, MaxClipboardHtmlBytes, ClipboardKind::Html};
    ClipboardData data{31, 6, ClipboardStatus::Ok, {}, ClipboardKind::Html, {}, html};
    const ClipboardData refused{32, 6, ClipboardStatus::TooLarge, {}, ClipboardKind::Html, {}, {}};
    ClipboardSet set{33, 42, QStringLiteral("café bold"), ClipboardKind::Html, {}, html};
    const ClipboardSet htmlOnly{34, 42, {}, ClipboardKind::Html, {}, html};

    Deframer deframer;
    deframer.feed(frame(offer) + frame(all) + frame(request) + frame(data) + frame(refused) + frame(set) + frame(htmlOnly));
    const auto offerRecord = deframer.next();
    const auto allRecord = deframer.next();
    const auto requestRecord = deframer.next();
    const auto dataRecord = deframer.next();
    const auto refusedRecord = deframer.next();
    const auto setRecord = deframer.next();
    const auto htmlOnlyRecord = deframer.next();
    QVERIFY(offerRecord && allRecord && requestRecord && dataRecord && refusedRecord && setRecord && htmlOnlyRecord);
    QCOMPARE(deframer.takeInvalidCount(), 0);
    QCOMPARE(clipboardOffer(*offerRecord), std::optional(offer));
    QCOMPARE(clipboardOffer(*allRecord), std::optional(all));
    QCOMPARE(clipboardRequest(*requestRecord), std::optional(request));
    QCOMPARE(clipboardData(*dataRecord), std::optional(data));
    QCOMPARE(clipboardData(*refusedRecord), std::optional(refused));
    QCOMPARE(clipboardSet(*setRecord), std::optional(set));
    QCOMPARE(clipboardSet(*htmlOnlyRecord), std::optional(htmlOnly));
    QVERIFY(frame(data).contains(html)); // raw UTF-8 on the wire
    // Flag bits above files are not read (flags 0 is the wire 23 "cleared" offer, valid).
    for (const quint8 flags : {quint8(16), quint8(32), quint8(0x80)}) {
        Deframer d;
        d.feed(frame(ClipboardOffer{9, flags}));
        QVERIFY(!clipboardOffer(*d.next()));
    }
    // A request's limit follows its kind: html may ask for 8 MiB, never more.
    for (const auto &bad : {ClipboardRequest{1, MaxClipboardHtmlBytes + 1, ClipboardKind::Html}, ClipboardRequest{1, 0, ClipboardKind::Html}}) {
        Deframer d;
        d.feed(frame(bad));
        QVERIFY(!clipboardRequest(*d.next()));
    }
    // Data: an Ok html has bytes, valid UTF-8, at most 8 MiB; a non-Ok status carries none.
    {
        auto empty = *dataRecord;
        empty.payload = empty.payload.left(18);
        QVERIFY(!clipboardData(empty));
        auto huge = *dataRecord;
        huge.payload = huge.payload.left(18) + QByteArray(MaxClipboardHtmlBytes + 1, 'a');
        QVERIFY(!clipboardData(huge));
        auto limit = *dataRecord;
        limit.payload = limit.payload.left(18) + QByteArray(MaxClipboardHtmlBytes, 'a');
        QVERIFY(clipboardData(limit));
        auto badUtf8 = *dataRecord;
        badUtf8.payload = badUtf8.payload.left(18) + QByteArray("<p>\xFF</p>");
        QVERIFY(!clipboardData(badUtf8));
        auto smuggled = *refusedRecord;
        smuggled.payload.append("<p>");
        QVERIFY(!clipboardData(smuggled));
    }
    // Set: [kind][u32 text length][text][html]. Length past the body, text over 1 MiB, empty html, html over 8 MiB, bad UTF-8.
    {
        const int header = 17;
        auto rebuilt = [&](quint32 declared, const QByteArray &text, const QByteArray &htmlBytes) {
            auto raw = *setRecord;
            QByteArray length(4, '\0');
            length[0] = char(declared >> 24);
            length[1] = char(declared >> 16);
            length[2] = char(declared >> 8);
            length[3] = char(declared);
            raw.payload = raw.payload.left(header) + length + text + htmlBytes;
            return raw;
        };
        QVERIFY(clipboardSet(rebuilt(3, "abc", html)));
        QVERIFY(!clipboardSet(rebuilt(99, "abc", html)));
        QVERIFY(!clipboardSet(rebuilt(3, "abc", {})));
        QVERIFY(!clipboardSet(rebuilt(MaxClipboardBytes + 1, QByteArray(MaxClipboardBytes + 1, 'a'), html)));
        QVERIFY(clipboardSet(rebuilt(MaxClipboardBytes, QByteArray(MaxClipboardBytes, 'a'), QByteArray(MaxClipboardHtmlBytes, 'h'))));
        QVERIFY(!clipboardSet(rebuilt(0, {}, QByteArray(MaxClipboardHtmlBytes + 1, 'h'))));
        QVERIFY(!clipboardSet(rebuilt(1, "\xFF", html)));
        QVERIFY(!clipboardSet(rebuilt(0, {}, "<p>\xFF")));
        auto truncated = *setRecord;
        truncated.payload = truncated.payload.left(header + 2);
        QVERIFY(!clipboardSet(truncated));
    }
}

void ConsoleWorkerWireTest::clipboardHtmlGatesAreStrict()
{
    const ControlState control{42, true};
    const ClipboardPolicy both{5, 42, true, true, false, false};
    const QByteArray html("<p>x</p>");
    const ClipboardSet set{9, 42, QStringLiteral("x"), ClipboardKind::Html, {}, html};
    QVERIFY(mayApplyClipboardSet(set, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, both, 9, true));
    QVERIFY(!mayApplyClipboardSet({9, 41, {}, ClipboardKind::Html, {}, html}, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet(set, control, {5, 42, true, false, false, false}, 8, true)); // client to host denied
    QVERIFY(!mayApplyClipboardSet(set, control, {6, 42, false, true, false, true}, 8, true));   // greeter policy, desktop worker
    QVERIFY(mayApplyClipboardSet(set, control, {6, 42, false, true, false, true}, 8, false));   // a greeter takes client html
    QVERIFY(!mayApplyClipboardSet({9, 42, {}, ClipboardKind::Html, {}, {}}, control, both, 8, true));
    QVERIFY(!mayApplyClipboardSet({9, 42, {}, ClipboardKind::Html, {}, QByteArray(MaxClipboardHtmlBytes + 1, 'a')}, control, both, 8, true));
    QVERIFY(mayApplyClipboardSet({9, 42, {}, ClipboardKind::Html, {}, QByteArray(MaxClipboardHtmlBytes, 'a')}, control, both, 8, true));
    const ClipboardRequest request{20, 1000, ClipboardKind::Html};
    QVERIFY(mayAnswerClipboardRequest(request, control, both, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, {5, 42, false, true, false, false}, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(request, control, {6, 42, false, true, false, true}, 19, false));
}

void ConsoleWorkerWireTest::protocolVersionIsTwenty()
{
    // The paired broker and worker must agree; a wire 20 record (no files kind) from an old peer is refused at the hello.
    QCOMPARE(ProtocolVersion, quint16(25));
    QCOMPARE(int(LastClipboardKind), int(ClipboardKind::Files));
}

// OPT-055 wave 2 (wire 17): Heartbeat carries exactly a sequence; LocalReclaim is a ControlState under its own kind.
void ConsoleWorkerWireTest::heartbeatAndLocalReclaimRecordsAreStrict()
{
    Deframer deframer;
    deframer.feed(frame(Heartbeat{7}) + frame(ControlState{9, true}, Kind::LocalReclaim));
    const auto beat = deframer.next();
    QVERIFY(beat);
    QCOMPARE(beat->kind, Kind::Heartbeat);
    QCOMPARE(heartbeat(*beat), std::optional<Heartbeat>(Heartbeat{7}));
    QVERIFY(!controlState(*beat, Kind::LocalReclaim));
    Record shorter = *beat, longer = *beat;
    shorter.payload.chop(1);
    longer.payload.append('x');
    QVERIFY(!heartbeat(shorter) && !heartbeat(longer));
    const auto reclaim = deframer.next();
    QVERIFY(reclaim);
    QCOMPARE(controlState(*reclaim, Kind::LocalReclaim), std::optional<ControlState>(ControlState{9, true}));
    QVERIFY(!controlState(*reclaim, Kind::LocalTakeover)); // never mistaken for a takeover
    QVERIFY(!controlState(*reclaim, Kind::HostScreensChanged));
    QVERIFY(!heartbeat(*reclaim));
    QVERIFY(HeartbeatHungAfterMs >= 10 * HeartbeatIntervalMs); // conservative: many missed beats before a verdict
}

void ConsoleWorkerWireTest::wireSixteenIsRefused()
{
    // A worker (or broker) still on wire 16 meets a 17 peer: the whole record is refused and the peer is reported.
    QByteArray old = frame(Heartbeat{1});
    old[4] = char(0);
    old[5] = char(16);
    Deframer deframer;
    deframer.feed(old);
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 1);
    QCOMPARE(deframer.mismatchedVersion(), std::optional<quint16>(16));
}

// OPT-071 (wire 18): HostPointer is exactly x, y and visible; nothing about keys or buttons can ride on it.
void ConsoleWorkerWireTest::hostPointerRecordIsStrictAndCarriesNoInputData()
{
    Deframer deframer;
    deframer.feed(frame(HostPointer{1930, 17, true}) + frame(HostPointer{0, 0, false}));
    const auto first = deframer.next();
    QVERIFY(first);
    QCOMPARE(first->kind, Kind::HostPointer);
    QCOMPARE(first->payload.size(), qsizetype(9)); // int32 x, int32 y, uint8 visible: no room for anything else
    QCOMPARE(hostPointer(*first), std::optional<HostPointer>(HostPointer{1930, 17, true}));
    QCOMPARE(hostPointer(*deframer.next()), std::optional<HostPointer>(HostPointer{0, 0, false}));
    QVERIFY(!deframer.next());
    QVERIFY(!heartbeat(*first) && !cursorShape(*first) && !controlState(*first, Kind::LocalReclaim));

    Record shorter = *first, longer = *first, flag = *first, wrongKind = *first;
    shorter.payload.chop(1);
    longer.payload.append('x');
    flag.payload[8] = char(2); // visible is 0 or 1
    wrongKind.kind = Kind::Heartbeat;
    QVERIFY(!hostPointer(shorter) && !hostPointer(longer) && !hostPointer(flag) && !hostPointer(wrongKind));
    // Out-of-range coordinates are not a pointer.
    for (const HostPointer bad : {HostPointer{-1, 0, true}, HostPointer{0, -1, true}, HostPointer{HostPointer::MaxCoordinate + 1, 0, true},
                                  HostPointer{0, HostPointer::MaxCoordinate + 1, true}}) {
        Deframer d;
        d.feed(frame(bad));
        const auto record = d.next();
        QVERIFY(record);
        QVERIFY(!hostPointer(*record));
    }
}

void ConsoleWorkerWireTest::wireSeventeenIsRefused()
{
    // A worker still on wire 17 (no HostPointer) meets a 18 peer: refused as a whole, and the peer's version is reported.
    QByteArray old = frame(Heartbeat{1});
    old[4] = char(0);
    old[5] = char(17);
    Deframer deframer;
    deframer.feed(old);
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 1);
    QCOMPARE(deframer.mismatchedVersion(), std::optional<quint16>(17));
}

// OPT-078 (wire 21): a worker still on wire 20 (no file records) meets a 21 peer: refused as a whole.
void ConsoleWorkerWireTest::wireTwentyIsRefused()
{
    QByteArray old = frame(Heartbeat{1});
    old[4] = char(0);
    old[5] = char(20);
    Deframer deframer;
    deframer.feed(old);
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 1);
    QCOMPARE(deframer.mismatchedVersion(), std::optional<quint16>(20));
}

// OPT-078 (wire 21): the policy carries the two file flags, the offer a files bit, a request the huge-file option, a Files data record its
// skipped count and a descriptor.
void ConsoleWorkerWireTest::fileClipboardRecordsCarryFilesAndPolicy()
{
    ClipboardPolicy policy{7, 42, true, true, false, false};
    policy.filesHostToClient = true;
    policy.filesClientToHost = true;
    ClipboardPolicy locked = policy;
    locked.locked = true;
    locked.filesClientToHost = false;
    Deframer d;
    d.feed(frame(policy) + frame(locked) + frame(ClipboardOffer{4, ClipboardOfferFiles}));
    QCOMPARE(clipboardPolicy(*d.next()), std::optional(policy));
    QCOMPARE(clipboardPolicy(*d.next()), std::optional(locked));
    QCOMPARE(clipboardOffer(*d.next()), std::optional(ClipboardOffer{4, ClipboardOfferFiles}));
    // A file direction needs its clipboard direction; the login screen shares no files.
    for (auto bad : {ClipboardPolicy{1, 1, false, true, false, false, true, false}, ClipboardPolicy{1, 1, true, false, false, false, false, true},
                     ClipboardPolicy{1, 1, false, true, false, true, false, true}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!clipboardPolicy(*e.next()));
    }
    // Files are announced alone.
    for (const quint8 flags : {quint8(ClipboardOfferFiles | ClipboardOfferText), quint8(ClipboardOfferFiles | ClipboardOfferHtml), quint8(ClipboardOfferFiles | ClipboardOfferImage)}) {
        Deframer e;
        e.feed(frame(ClipboardOffer{1, flags}));
        QVERIFY(!clipboardOffer(*e.next()));
    }
    // A Files request: the option is only for Files, and the cap is the descriptor's.
    {
        ClipboardRequest request{3, MaxClipboardFileListBytes, ClipboardKind::Files, true};
        Deframer e;
        e.feed(frame(request));
        QCOMPARE(clipboardRequest(*e.next()), std::optional(request));
        Deframer f;
        f.feed(frame(ClipboardRequest{3, 100, ClipboardKind::Text, true}));
        QVERIFY(!clipboardRequest(*f.next()));
        Deframer g;
        g.feed(frame(ClipboardRequest{3, MaxClipboardFileListBytes + 1, ClipboardKind::Files, false}));
        QVERIFY(!clipboardRequest(*g.next()));
    }
    // A Files answer: skipped count then a descriptor of exactly 4 + n x 592 bytes.
    {
        const auto encoded = ClipboardFileDescriptor::encode({{QStringLiteral("a.txt"), false, 5, std::nullopt}, {QStringLiteral("dir"), true, 0, std::nullopt}});
        QVERIFY(encoded.ok());
        ClipboardData data;
        data.requestId = 9;
        data.seq = 4;
        data.status = ClipboardStatus::Ok;
        data.kind = ClipboardKind::Files;
        data.files = encoded.data;
        data.skipped = 3;
        Deframer e;
        e.feed(frame(data));
        const auto record = e.next();
        QVERIFY(record);
        QCOMPARE(clipboardData(*record), std::optional(data));
        auto truncated = *record;
        truncated.payload.chop(1);
        QVERIFY(!clipboardData(truncated));
        auto extra = *record;
        extra.payload.append('x');
        QVERIFY(!clipboardData(extra));
        auto empty = data;
        empty.files = QByteArray(4, '\0'); // zero entries is not an Ok answer
        Deframer f;
        f.feed(frame(empty));
        QVERIFY(!clipboardData(*f.next()));
        // A refusal carries nothing.
        ClipboardData denied;
        denied.requestId = 9;
        denied.seq = 4;
        denied.status = ClipboardStatus::TooLarge;
        denied.kind = ClipboardKind::Files;
        Deframer g;
        g.feed(frame(denied));
        QCOMPARE(clipboardData(*g.next()), std::optional(denied));
        // The largest descriptor (100 000 entries) fits the record limit.
        ClipboardData big = data;
        big.files = QByteArray(MaxClipboardFileListBytes, '\0');
        Deframer h;
        h.feed(frame(big));
        const auto bigRecord = h.next();
        QVERIFY(bigRecord);
        QVERIFY(clipboardData(*bigRecord));
        auto tooBig = *bigRecord;
        tooBig.payload.append(QByteArray(ClipboardFileDescriptor::DescriptorBytes, '\0'));
        QVERIFY(!clipboardData(tooBig));
    }
}

void ConsoleWorkerWireTest::fileRecordsRoundTripAndAreBounded()
{
    const FileLock lock{5, 0xdeadbeef};
    const FileUnlock unlock{0xdeadbeef};
    const FileRead read{9, 5, 3, 0x1'0000'0123ULL, 256 * 1024};
    const FileReadResult ok{9, FileReadStatus::Ok, QByteArray(1000, 'x')};
    const FileReadResult changed{9, FileReadStatus::Changed, {}};
    const FileCancel cancel{5};
    Deframer d;
    d.feed(frame(lock) + frame(unlock) + frame(read) + frame(ok) + frame(changed) + frame(cancel));
    const auto lockRecord = d.next();
    const auto unlockRecord = d.next();
    const auto readRecord = d.next();
    const auto okRecord = d.next();
    const auto changedRecord = d.next();
    const auto cancelRecord = d.next();
    QVERIFY(lockRecord && unlockRecord && readRecord && okRecord && changedRecord && cancelRecord);
    QCOMPARE(d.takeInvalidCount(), 0);
    QCOMPARE(fileLock(*lockRecord), std::optional(lock));
    QCOMPARE(fileUnlock(*unlockRecord), std::optional(unlock));
    QCOMPARE(fileRead(*readRecord), std::optional(read));
    QCOMPARE(fileReadResult(*okRecord), std::optional(ok));
    QCOMPARE(fileReadResult(*changedRecord), std::optional(changed));
    QCOMPARE(fileCancel(*cancelRecord), std::optional(cancel));
    QCOMPARE(fileRead(*readRecord)->offset, quint64(0x1'0000'0123ULL)); // 64-bit offsets survive
    // Each record reads only as its own kind, and truncation or a trailing byte refuses it.
    QVERIFY(!fileUnlock(*lockRecord) && !fileLock(*readRecord) && !fileCancel(*readRecord));
    for (const auto *record : {&*lockRecord, &*unlockRecord, &*readRecord, &*cancelRecord}) {
        auto shorter = *record;
        shorter.payload.chop(1);
        auto longer = *record;
        longer.payload.append('x');
        switch (record->kind) {
        case Kind::FileLock: QVERIFY(!fileLock(shorter) && !fileLock(longer)); break;
        case Kind::FileUnlock: QVERIFY(!fileUnlock(shorter) && !fileUnlock(longer)); break;
        case Kind::FileRead: QVERIFY(!fileRead(shorter) && !fileRead(longer)); break;
        case Kind::FileCancel: QVERIFY(!fileCancel(shorter) && !fileCancel(longer)); break;
        default: QFAIL("unexpected record kind"); break;
        }
    }
    // Bounds: ids 0, no bytes, more than the ceiling, an offset that overflows 64 bits.
    for (const auto &bad : {FileRead{0, 5, 0, 0, 10}, FileRead{1, 0, 0, 0, 10}, FileRead{1, 5, 0, 0, 0}, FileRead{1, 5, 0, 0, MaxFileReadBytes + 1},
                            FileRead{1, 5, 0, ~quint64(0) - 9, 10}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!fileRead(*e.next()));
    }
    QVERIFY(fileRead(*[]() { Deframer e; e.feed(frame(FileRead{1, 5, 0, ~quint64(0) - 10, 10})); return e.next(); }()));
    QVERIFY(fileRead(*[]() { Deframer e; e.feed(frame(FileRead{1, 5, 0, 0, MaxFileReadBytes})); return e.next(); }()));
    for (const auto &bad : {FileLock{0, 1}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!fileLock(*e.next()));
    }
    // Results: id 0, an unknown status, an Ok without bytes, bytes on a failure, too many bytes.
    {
        Deframer e;
        e.feed(frame(FileReadResult{0, FileReadStatus::Gone, {}}));
        QVERIFY(!fileReadResult(*e.next()));
        auto raw = *changedRecord;
        raw.payload[8] = char(LastFileReadStatus + 1);
        QVERIFY(!fileReadResult(raw));
        Deframer f;
        f.feed(frame(FileReadResult{1, FileReadStatus::Ok, {}}));
        QVERIFY(!fileReadResult(*f.next()));
        auto smuggled = *changedRecord;
        smuggled.payload.append("secret");
        QVERIFY(!fileReadResult(smuggled));
        auto huge = *okRecord;
        huge.payload = huge.payload.left(9) + QByteArray(MaxFileReadBytes + 1, 'a');
        QVERIFY(!fileReadResult(huge));
        auto limit = *okRecord;
        limit.payload = limit.payload.left(9) + QByteArray(MaxFileReadBytes, 'a');
        QVERIFY(fileReadResult(limit));
        // frame() sends no bytes on a failure even if the struct holds some
        Deframer g;
        g.feed(frame(FileReadResult{2, FileReadStatus::Gone, QByteArray("leak")}));
        QVERIFY(fileReadResult(*g.next())->data.isEmpty());
    }
}

void ConsoleWorkerWireTest::fileGatesAreStrict()
{
    const ControlState control{42, true};
    ClipboardPolicy files{5, 42, true, true, false, false};
    files.filesHostToClient = true;
    QVERIFY(mayServeFiles(control, files, true));
    QVERIFY(!mayServeFiles({42, false}, files, true)); // control inactive
    QVERIFY(!mayServeFiles({43, true}, files, true)); // another generation
    QVERIFY(!mayServeFiles({0, true}, files, true));
    QVERIFY(!mayServeFiles(control, files, false)); // not a desktop worker
    auto noFiles = files;
    noFiles.filesHostToClient = false;
    QVERIFY(!mayServeFiles(control, noFiles, true));
    auto stale = files;
    stale.controlGeneration = 41;
    QVERIFY(!mayServeFiles(control, stale, true));
    auto noHost = files;
    noHost.hostToClient = false;
    QVERIFY(!mayServeFiles(control, noHost, true));
    // A Files list request needs the files flag; a text request does not.
    const ClipboardRequest list{20, 1000, ClipboardKind::Files};
    const ClipboardRequest text{20, 1000};
    QVERIFY(mayAnswerClipboardRequest(list, control, files, 19, true));
    QVERIFY(!mayAnswerClipboardRequest(list, control, noFiles, 19, true));
    QVERIFY(mayAnswerClipboardRequest(text, control, noFiles, 19, true));
}

// GAP-G1 (wire 23): a ClipboardOffer with flags 0 says "nothing is offered any more"; it round-trips, needs a seq and the exact size, and a
// worker still on wire 22 (an offer always had a format) is refused as a whole.
void ConsoleWorkerWireTest::clearedClipboardOfferRoundTripsAndWireTwentyTwoIsRefused()
{
    QCOMPARE(ProtocolVersion, quint16(25));
    Deframer d;
    d.feed(frame(ClipboardOffer{7, 0}));
    const auto record = d.next();
    QVERIFY(record);
    QCOMPARE(record->kind, Kind::ClipboardOffer);
    QCOMPARE(clipboardOffer(*record), std::optional(ClipboardOffer{7, 0}));
    for (const quint8 flags : {ClipboardOfferText, ClipboardOfferImage, ClipboardOfferHtml, ClipboardOfferFiles, quint8(ClipboardOfferText | ClipboardOfferImage)}) {
        Deframer e;
        e.feed(frame(ClipboardOffer{8, flags}));
        QCOMPARE(clipboardOffer(*e.next()), std::optional(ClipboardOffer{8, flags}));
    }
    // a zero seq is never valid, with or without a format; a short or long payload is not an offer
    Deframer zeroSeq;
    zeroSeq.feed(frame(ClipboardOffer{0, 0}));
    QVERIFY(!clipboardOffer(*zeroSeq.next()));
    Record shorter = *record;
    shorter.payload.chop(1);
    Record longer = *record;
    longer.payload.append(char(0));
    QVERIFY(!clipboardOffer(shorter) && !clipboardOffer(longer));
    // files are still announced alone
    Deframer mixed;
    mixed.feed(frame(ClipboardOffer{9, quint8(ClipboardOfferFiles | ClipboardOfferText)}));
    QVERIFY(!clipboardOffer(*mixed.next()));
    // wire 22 is refused as a whole
    QByteArray old = frame(Heartbeat{1});
    old[4] = char(0);
    old[5] = char(22);
    Deframer stale;
    stale.feed(old);
    QVERIFY(!stale.next());
    QCOMPARE(stale.takeInvalidCount(), 1);
    QCOMPARE(stale.mismatchedVersion(), std::optional<quint16>(22));
}

// OPT-078 phase 3 (wire 22): a worker still on wire 21 (host-to-client files only) meets a 22 peer: refused as a whole.
void ConsoleWorkerWireTest::wireTwentyOneIsRefused()
{
    QByteArray old = frame(Heartbeat{1});
    old[4] = char(0);
    old[5] = char(21);
    Deframer deframer;
    deframer.feed(old);
    QVERIFY(!deframer.next());
    QCOMPARE(deframer.takeInvalidCount(), 1);
    QCOMPARE(deframer.mismatchedVersion(), std::optional<quint16>(21));
}

// OPT-078 phase 3 (wire 22): the six client-to-host file records.
void ConsoleWorkerWireTest::filePushRecordsRoundTripAndAreBounded()
{
    const auto descriptor = ClipboardFileDescriptor::encode({{QStringLiteral("a.txt"), false, 5, std::nullopt}, {QStringLiteral("dir"), true, 0, std::nullopt}}).data;
    const FilePushOffer offer{9, true, 3ULL << 30, descriptor};
    const FilePushReply accepted{9, true, FilePushReason::None, 1, 1, 2, 5, 0, 0};
    const FilePushReply refused{9, false, FilePushReason::NoSpace, 0, 0, 0, 12ULL << 30, 3ULL << 30, 14ULL << 30};
    const FilePushData data{9, 4, 0x1'0000'0123ULL, QByteArray(256 * 1024, 'x')};
    const FilePushAck ack{9, 4, 0x1'0000'0123ULL, 256 * 1024, ClipboardFileFetch::AckStatus::Ok};
    const FilePushCancel cancel{9, FilePushCancelReason::Replaced};
    const FilePushState state{9, FilePushPhase::Staging, FilePushReason::None, 100, 5000};
    const FilePushState failed{9, FilePushPhase::Failed, FilePushReason::NoSpace, 100, 5000};
    Deframer d;
    d.feed(frame(offer) + frame(accepted) + frame(refused) + frame(data) + frame(ack) + frame(cancel) + frame(state) + frame(failed));
    const auto offerRecord = d.next();
    const auto acceptedRecord = d.next();
    const auto refusedRecord = d.next();
    const auto dataRecord = d.next();
    const auto ackRecord = d.next();
    const auto cancelRecord = d.next();
    const auto stateRecord = d.next();
    const auto failedRecord = d.next();
    QVERIFY(offerRecord && acceptedRecord && refusedRecord && dataRecord && ackRecord && cancelRecord && stateRecord && failedRecord);
    QCOMPARE(d.takeInvalidCount(), 0);
    QCOMPARE(filePushOffer(*offerRecord), std::optional(offer));
    QCOMPARE(filePushReply(*acceptedRecord), std::optional(accepted));
    QCOMPARE(filePushReply(*refusedRecord), std::optional(refused));
    QCOMPARE(filePushData(*dataRecord), std::optional(data));
    QCOMPARE(filePushAck(*ackRecord), std::optional(ack));
    QCOMPARE(filePushCancel(*cancelRecord), std::optional(cancel));
    QCOMPARE(filePushState(*stateRecord), std::optional(state));
    QCOMPARE(filePushState(*failedRecord), std::optional(failed));
    QCOMPARE(filePushData(*dataRecord)->offset, quint64(0x1'0000'0123ULL)); // 64-bit offsets survive
    QCOMPARE(filePushOffer(*offerRecord)->reserveBytes, quint64(3ULL << 30));
    // Each record reads only as its own kind; truncation and a trailing byte refuse it (a data record's body is its tail, so only a short header fails there).
    QVERIFY(!filePushReply(*offerRecord) && !filePushAck(*dataRecord) && !filePushCancel(*stateRecord) && !filePushState(*cancelRecord));
    for (const auto *record : {&*acceptedRecord, &*ackRecord, &*cancelRecord, &*stateRecord}) {
        auto shorter = *record;
        shorter.payload.chop(1);
        auto longer = *record;
        longer.payload.append('x');
        switch (record->kind) {
        case Kind::FilePushReply: QVERIFY(!filePushReply(shorter) && !filePushReply(longer)); break;
        case Kind::FilePushAck: QVERIFY(!filePushAck(shorter) && !filePushAck(longer)); break;
        case Kind::FilePushCancel: QVERIFY(!filePushCancel(shorter) && !filePushCancel(longer)); break;
        default: QVERIFY(!filePushState(shorter) && !filePushState(longer)); break;
        }
    }
    // Offer: seq 0, the descriptor not a whole number of entries, none, over the limit, an unknown option bit.
    {
        for (const auto &bad : {FilePushOffer{0, false, 0, descriptor}, FilePushOffer{1, false, 0, descriptor.left(descriptor.size() - 1)},
                                FilePushOffer{1, false, 0, QByteArray(4, '\0')}, FilePushOffer{1, false, 0, QByteArray()},
                                FilePushOffer{1, false, 0, QByteArray(4 + 592 * ClipboardFileLimits::MaxEntries + 592, '\0')}}) {
            Deframer e;
            e.feed(frame(bad));
            QVERIFY(!filePushOffer(*e.next()));
        }
        auto raw = *offerRecord;
        raw.payload[8] = char(2);
        QVERIFY(!filePushOffer(raw));
        Deframer big;
        big.feed(frame(FilePushOffer{1, false, 0, QByteArray(MaxClipboardFileListBytes, '\0')}));
        QVERIFY(filePushOffer(*big.next())); // the largest descriptor fits the record limit
    }
    // Reply: seq 0; accepted with a reason; refused without one; unknown reason.
    for (const auto &bad : {FilePushReply{0, true, FilePushReason::None, 1, 0, 0, 1, 0, 0}, FilePushReply{1, true, FilePushReason::NoSpace, 1, 0, 0, 1, 0, 0},
                            FilePushReply{1, false, FilePushReason::None, 0, 0, 0, 0, 0, 0}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!filePushReply(*e.next()));
    }
    {
        auto raw = *refusedRecord;
        raw.payload[9] = char(LastFilePushReason + 1);
        QVERIFY(!filePushReply(raw));
    }
    // Data: seq 0, no bytes, more than the range ceiling; exactly the ceiling is fine.
    for (const auto &bad : {FilePushData{0, 0, 0, QByteArray(10, 'x')}, FilePushData{1, 0, 0, QByteArray()}, FilePushData{1, 0, 0, QByteArray(MaxFileReadBytes + 1, 'x')},
                            FilePushData{1, 0, ~quint64(0) - 9, QByteArray(10, 'x')}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!filePushData(*e.next()));
    }
    {
        Deframer e;
        e.feed(frame(FilePushData{1, 0, 0, QByteArray(MaxFileReadBytes, 'x')}));
        QVERIFY(filePushData(*e.next()));
        Deframer f;
        f.feed(frame(FilePushData{1, 0, ~quint64(0) - 10, QByteArray(10, 'x')}));
        QVERIFY(filePushData(*f.next()));
    }
    // Ack: seq 0, no length, a length over the ceiling, an unknown status, an overflowing range.
    for (const auto &bad : {FilePushAck{0, 0, 0, 10, ClipboardFileFetch::AckStatus::Ok}, FilePushAck{1, 0, 0, 0, ClipboardFileFetch::AckStatus::Ok},
                            FilePushAck{1, 0, 0, MaxFileReadBytes + 1, ClipboardFileFetch::AckStatus::Ok}, FilePushAck{1, 0, ~quint64(0) - 9, 10, ClipboardFileFetch::AckStatus::Ok}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!filePushAck(*e.next()));
    }
    {
        auto raw = *ackRecord;
        raw.payload[24] = char(ClipboardFileFetch::LastAckStatus + 1);
        QVERIFY(!filePushAck(raw));
        auto rawCancel = *cancelRecord;
        rawCancel.payload[8] = char(LastFilePushCancelReason + 1);
        QVERIFY(!filePushCancel(rawCancel));
    }
    // Cancel seq 0 means every transfer.
    {
        Deframer e;
        e.feed(frame(FilePushCancel{0, FilePushCancelReason::ConnectionEnded}));
        QCOMPARE(filePushCancel(*e.next()), std::optional(FilePushCancel{0, FilePushCancelReason::ConnectionEnded}));
    }
    // State: seq 0, done beyond total, a failure with no reason, a reason on a non-failure, unknown phase.
    for (const auto &bad : {FilePushState{0, FilePushPhase::Staging, FilePushReason::None, 0, 1}, FilePushState{1, FilePushPhase::Staging, FilePushReason::None, 2, 1},
                            FilePushState{1, FilePushPhase::Failed, FilePushReason::None, 0, 1}, FilePushState{1, FilePushPhase::Done, FilePushReason::NoSpace, 1, 1}}) {
        Deframer e;
        e.feed(frame(bad));
        QVERIFY(!filePushState(*e.next()));
    }
    {
        auto raw = *stateRecord;
        raw.payload[8] = char(LastFilePushPhase + 1);
        QVERIFY(!filePushState(raw));
    }
}

// OPT-078 phase 3 (spec 4.5): the worker stages only for the active controller, with the file flag, on a desktop worker.
void ConsoleWorkerWireTest::filePushGateIsStrict()
{
    const ControlState control{42, true};
    ClipboardPolicy files{5, 42, true, true, false, false};
    files.filesClientToHost = true;
    QVERIFY(mayStageFiles(control, files, true));
    QVERIFY(!mayStageFiles({42, false}, files, true)); // control inactive
    QVERIFY(!mayStageFiles({43, true}, files, true)); // another generation
    QVERIFY(!mayStageFiles({0, true}, files, true));
    QVERIFY(!mayStageFiles(control, files, false)); // not a desktop worker
    auto noFiles = files;
    noFiles.filesClientToHost = false;
    QVERIFY(!mayStageFiles(control, noFiles, true)); // locked desktops lose the flag for new transfers
    auto stale = files;
    stale.controlGeneration = 41;
    QVERIFY(!mayStageFiles(control, stale, true));
    auto noClient = files;
    noClient.clientToHost = false;
    QVERIFY(!mayStageFiles(control, noClient, true));
    auto greeter = files;
    greeter.greeter = true;
    QVERIFY(!mayStageFiles(control, greeter, true));
    // host-to-client files do not stage
    auto hostOnly = files;
    hostOnly.filesClientToHost = false;
    hostOnly.filesHostToClient = true;
    QVERIFY(!mayStageFiles(control, hostOnly, true));
}

void ConsoleWorkerWireTest::helloAcceptsUidZeroOnlyForTheLoginWindow()
{
    const auto decode = [](const Hello &greeting) -> std::optional<Hello> {
        Deframer deframer;
        deframer.feed(frame(greeting));
        const auto record = deframer.next();
        return record ? hello(*record) : std::nullopt;
    };
    QVERIFY(decode({LoginWindowSeat::sessionId(), 0, QByteArray("t")}));
    QVERIFY(!decode({QStringLiteral("console-0"), 0, QByteArray("t")}));    // root claiming a user desktop
    QVERIFY(!decode({LoginWindowSeat::sessionId(), 501, QByteArray("t")})); // the login window id from a user
    QVERIFY(decode({QStringLiteral("console-501"), 501, QByteArray("t")}));
}

QTEST_GUILESS_MAIN(ConsoleWorkerWireTest)

#include "ConsoleWorkerWireTest.moc"
