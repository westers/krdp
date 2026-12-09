// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QElapsedTimer>
#include <QMutex>
#include <QTest>

#include "TestPatternSource.h"
#include "VtEncoder.h"

using namespace KRdp;

namespace
{
struct Packet {
    QByteArray data;
    bool key = false;
};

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
