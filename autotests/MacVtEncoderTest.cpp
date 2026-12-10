// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <atomic>

#include <QElapsedTimer>
#include <QMutex>
#include <QTest>

#include <CoreMedia/CoreMedia.h>

#include "TestPatternSource.h"
#include "VtEncoder.h"

using namespace KRdp;

namespace
{
struct Packet {
    QByteArray data;
    bool key = false;
};

/** The NAL units of an Annex B stream, without their start codes. */
QList<QByteArray> splitNals(const QByteArray &annexB)
{
    const QByteArray startCode("\0\0\0\1", 4);
    QList<QByteArray> nals;
    qsizetype at = annexB.indexOf(startCode);
    while (at >= 0) {
        const qsizetype next = annexB.indexOf(startCode, at + 4);
        nals.append(annexB.mid(at + 4, next < 0 ? -1 : next - at - 4));
        at = next;
    }
    return nals;
}

/** One real keyframe from the hardware encoder. */
QByteArray encodeOneKeyFrame()
{
    QMutex mutex;
    QByteArray first;
    VtEncoder encoder;
    QString error;
    if (!encoder.open({QSize(640, 480), 30, 80, VideoCodec::Avc420},
                      [&](const QByteArray &data, bool key) {
                          QMutexLocker lock(&mutex);
                          if (first.isEmpty() && key) first = data;
                      },
                      &error)) {
        return {};
    }
    TestPatternSource source(QSize(640, 480));
    int sent = 0;
    source.start(30, [&](CVPixelBufferRef image, const FrameSource::Geometry &) { if (sent < 1) encoder.encode(image, ++sent * 33333); }, {});
    for (int i = 0; i < 100 && sent < 1; ++i) QTest::qWait(50);
    source.stop();
    encoder.flush();
    QMutexLocker lock(&mutex);
    return first;
}

/** A sample whose NAL units are \a nals behind a length prefix of \a prefix bytes, described by SPS and PPS from the keyframe. */
CMSampleBufferRef makeSample(const QList<QByteArray> &keyFrameNals, int prefix, QByteArray &storage)
{
    QList<QByteArray> parameterSets;
    for (const auto &nal : keyFrameNals) {
        if (nal.isEmpty()) return nullptr;
        const int type = quint8(nal[0]) & 0x1f;
        if (type == 7 || type == 8) parameterSets.append(nal);
        else {
            for (int shift = prefix - 1; shift >= 0; --shift) storage.append(char((nal.size() >> (8 * shift)) & 0xff));
            storage += nal;
        }
    }
    if (parameterSets.size() < 2) return nullptr; // no SPS and PPS to describe the sample
    const uint8_t *pointers[] = {reinterpret_cast<const uint8_t *>(parameterSets[0].constData()), reinterpret_cast<const uint8_t *>(parameterSets[1].constData())};
    const size_t sizes[] = {size_t(parameterSets[0].size()), size_t(parameterSets[1].size())};
    CMFormatDescriptionRef format = nullptr;
    if (CMVideoFormatDescriptionCreateFromH264ParameterSets(nullptr, 2, pointers, sizes, prefix, &format) != noErr) return nullptr;
    CMBlockBufferRef block = nullptr;
    CMBlockBufferCreateWithMemoryBlock(nullptr, storage.data(), size_t(storage.size()), kCFAllocatorNull, nullptr, 0, size_t(storage.size()), 0, &block);
    CMSampleBufferRef sample = nullptr;
    const size_t length = size_t(storage.size());
    CMSampleBufferCreateReady(nullptr, block, format, 1, 0, nullptr, 1, &length, &sample);
    CFRelease(block);
    CFRelease(format);
    return sample;
}

/** Releases a CoreFoundation object when the test function ends, also when a QVERIFY returns early. */
struct CfGuard {
    CFTypeRef ref;
    ~CfGuard() { if (ref) CFRelease(ref); }
};

/** A sample over \a storage with the format description of \a like. */
CMSampleBufferRef sampleOver(const QByteArray &storage, CMSampleBufferRef like)
{
    CMBlockBufferRef block = nullptr;
    CMBlockBufferCreateWithMemoryBlock(nullptr, const_cast<char *>(storage.constData()), size_t(storage.size()), kCFAllocatorNull, nullptr, 0, size_t(storage.size()), 0, &block);
    if (!block) return nullptr;
    CMSampleBufferRef sample = nullptr;
    const size_t length = size_t(storage.size());
    CMSampleBufferCreateReady(nullptr, block, CMSampleBufferGetFormatDescription(like), 1, 0, nullptr, 1, &length, &sample);
    CFRelease(block);
    return sample;
}

int firstNalType(const QByteArray &data, bool hevc)
{
    if (data.size() < 5 || !data.startsWith(QByteArray("\0\0\0\1", 4))) return -1;
    return hevc ? (quint8(data[4]) >> 1) & 0x3f : quint8(data[4]) & 0x1f;
}
}

class MacVtEncoderTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void bitRateFollowsQualityAndSize()
    {
        QVERIFY(VtEncoder::bitRate({1920, 1080}, 60, 100) > VtEncoder::bitRate({1920, 1080}, 60, 20));
        QVERIFY(VtEncoder::bitRate({3840, 2160}, 60, 80) > VtEncoder::bitRate({1920, 1080}, 60, 80));
        QCOMPARE(VtEncoder::bitRate({16, 16}, 1, 0), 500000);
    }

    void keyframesCarryParameterSets_data()
    {
        QTest::addColumn<bool>("hevc");
        QTest::newRow("h264") << false;
        QTest::newRow("hevc") << true;
    }

    void keyframesCarryParameterSets()
    {
        QFETCH(bool, hevc);
        QMutex mutex;
        QList<Packet> packets;
        VtEncoder encoder;
        QString error;
        QVERIFY2(encoder.open({QSize(640, 480), 30, 80, hevc ? VideoCodec::Hevc : VideoCodec::Avc420},
                              [&](const QByteArray &data, bool key) {
                                  QMutexLocker lock(&mutex);
                                  packets.append({data, key});
                              },
                              &error),
                 qPrintable(error));
        TestPatternSource source(QSize(640, 480));
        int sent = 0;
        source.start(
            30,
            [&](CVPixelBufferRef image, const FrameSource::Geometry &) {
                if (sent == 5) encoder.requestKeyFrame();
                if (sent < 8) encoder.encode(image, ++sent * 33333);
            },
            {});
        QTRY_COMPARE_WITH_TIMEOUT(sent, 8, 5000);
        source.stop();
        encoder.flush();
        QMutexLocker lock(&mutex);
        for (int i = 0; i < packets.size(); ++i)
            qInfo("%s packet %d: %d bytes, key=%d, first NAL %d", hevc ? "hevc" : "h264", i, int(packets[i].data.size()), packets[i].key, firstNalType(packets[i].data, hevc));
        QCOMPARE(packets.size(), 8);
        const int parameterSet = hevc ? 32 : 7; // VPS, SPS
        QVERIFY(packets[0].key);
        QCOMPARE(firstNalType(packets[0].data, hevc), parameterSet);
        QVERIFY(!packets[1].key);
        QVERIFY(firstNalType(packets[1].data, hevc) >= 0);
        QVERIFY(firstNalType(packets[1].data, hevc) != parameterSet);
        QVERIFY(packets[5].key);
        QCOMPARE(firstNalType(packets[5].data, hevc), parameterSet);
    }

    void aPictureOfAnotherSizeIsRefused()
    {
        VtEncoder encoder;
        QString error;
        QVERIFY2(encoder.open({QSize(640, 480), 30, 80, VideoCodec::Avc420}, [](const QByteArray &, bool) {}, &error), qPrintable(error));
        TestPatternSource wrong(QSize(320, 240));
        std::atomic<int> calls{0};
        std::atomic<bool> accepted{true};
        wrong.start(30, [&](CVPixelBufferRef image, const FrameSource::Geometry &) { ++calls; accepted = encoder.encode(image, 0); }, {});
        QTRY_VERIFY_WITH_TIMEOUT(calls > 0, 5000);
        wrong.stop();
        QVERIFY(!accepted);
    }

    void theNalLengthPrefixComesFromTheFormatDescription()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QVERIFY(nals.size() >= 3); // SPS, PPS, picture
        for (const int prefix : {2, 4}) { // a 1-byte prefix cannot hold a picture of this size
            QByteArray storage;
            CMSampleBufferRef sample = makeSample(nals, prefix, storage);
            QVERIFY2(sample, "cannot build a test sample");
            const CfGuard sampleGuard{sample};
            QByteArray expected;
            for (const auto &nal : nals) expected += QByteArray("\0\0\0\1", 4) + nal;
            QCOMPARE(VtEncoder::toAnnexB(sample, false, true), expected);
            QByteArray withoutSets;
            for (const auto &nal : nals) {
                const int type = quint8(nal[0]) & 0x1f;
                if (type != 7 && type != 8) withoutSets += QByteArray("\0\0\0\1", 4) + nal;
            }
            QCOMPARE(VtEncoder::toAnnexB(sample, false, false), withoutSets);
        }
    }

    void aSampleThatIsNotWhatItsFormatSaysGivesNothing()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QVERIFY(nals.size() >= 3);
        QByteArray storage;
        CMSampleBufferRef sample = makeSample(nals, 4, storage);
        QVERIFY(sample);
        const CfGuard sampleGuard{sample};
        QVERIFY(!VtEncoder::toAnnexB(sample, false, true).isEmpty()); // the unbroken sample converts

        // A stray byte after the last unit: fewer bytes than a length prefix.
        QByteArray stray = storage + QByteArray(1, '\1');
        CMSampleBufferRef strayed = sampleOver(stray, sample);
        QVERIFY(strayed);
        const CfGuard strayGuard{strayed};
        QVERIFY(VtEncoder::toAnnexB(strayed, false, true).isEmpty());

        // A length prefix larger than what is left: must not read beyond the buffer.
        QByteArray overlong = storage;
        overlong[0] = char(0x7f); // first unit now claims about 2 GiB
        CMSampleBufferRef over = sampleOver(overlong, sample);
        QVERIFY(over);
        const CfGuard overGuard{over};
        QVERIFY(VtEncoder::toAnnexB(over, false, true).isEmpty());

        // A prefix just one byte past the end of the data.
        QByteArray oneTooLong = storage;
        const int wrong = int(storage.size()) - 4 + 1;
        for (int i = 0; i < 4; ++i) oneTooLong[i] = char((wrong >> (8 * (3 - i))) & 0xff);
        CMSampleBufferRef edge = sampleOver(oneTooLong, sample);
        QVERIFY(edge);
        const CfGuard edgeGuard{edge};
        QVERIFY(VtEncoder::toAnnexB(edge, false, true).isEmpty());
    }

    void aZeroLengthUnitGivesNothingNotABareStartCode()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QVERIFY(nals.size() >= 3);
        QByteArray storage;
        CMSampleBufferRef sample = makeSample(nals, 4, storage);
        QVERIFY(sample);
        const CfGuard sampleGuard{sample};
        QByteArray withEmpty = QByteArray(4, '\0') + storage; // an empty unit first
        CMSampleBufferRef bad = sampleOver(withEmpty, sample);
        QVERIFY(bad);
        const CfGuard badGuard{bad};
        QVERIFY(VtEncoder::toAnnexB(bad, false, false).isEmpty());
    }

    void onlyNotSyncTrueMarksADependentFrame()
    {
        const QList<QByteArray> nals = splitNals(encodeOneKeyFrame());
        QByteArray storage;
        CMSampleBufferRef sample = makeSample(nals, 4, storage);
        QVERIFY(sample);
        const CfGuard sampleGuard{sample};
        QVERIFY(VtEncoder::isKeyFrameSample(sample)); // no attachment: a sync sample
        const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, true);
        const auto dictionary = const_cast<CFMutableDictionaryRef>(static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0)));
        CFDictionarySetValue(dictionary, kCMSampleAttachmentKey_NotSync, kCFBooleanFalse);
        QVERIFY(VtEncoder::isKeyFrameSample(sample));
        CFDictionarySetValue(dictionary, kCMSampleAttachmentKey_NotSync, kCFBooleanTrue);
        QVERIFY(!VtEncoder::isKeyFrameSample(sample));
    }

    void otherCodecsAreRefused()
    {
        VtEncoder encoder;
        QString error;
        QVERIFY(!encoder.open({QSize(640, 480), 30, 80, VideoCodec::Av1}, {}, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!encoder.isOpen());
    }
};

QTEST_GUILESS_MAIN(MacVtEncoderTest)
#include "MacVtEncoderTest.moc"
