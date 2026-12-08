// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "platform/MediaEndpoints.h"

using namespace KRdp;

class MediaEndpointsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void factoriesGiveIdleEndpoints()
    {
        auto playback = Platform::createAudioPlaybackSource();
        auto microphone = Platform::createMicrophoneSink();
        auto camera = Platform::createCameraSink();
        QVERIFY(playback && microphone && camera);
        QCOMPARE(microphone->state(), MicrophoneSink::State::Stopped);
        QVERIFY(!microphone->consumerActive());
        QVERIFY(!camera->ready());
        QVERIFY(!camera->captureRequested());
        QVERIFY(camera->error().isEmpty());
        QVERIFY(playback->take().isEmpty());
    }

    void stoppingNothingOrAnIdleEndpointFinishes()
    {
        Platform::stopAudioPlaybackSource(nullptr);
        Platform::stopAudioPlaybackSource(Platform::createAudioPlaybackSource());
        QVERIFY(Platform::waitForAudioStops(5000));
    }
};

QTEST_GUILESS_MAIN(MediaEndpointsTest)
#include "MediaEndpointsTest.moc"
