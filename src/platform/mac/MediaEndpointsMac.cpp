// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "../MediaEndpoints.h"

namespace KRdp::Platform
{
namespace
{
// No audio, microphone or camera in this build: every start() fails and nothing is ever produced.
class NoPlayback final : public AudioPlaybackSource
{
public:
    bool start(const QString &) override { return false; }
    bool startIsolated(const QString &) override { return false; }
    QByteArray take() override { return {}; }
    void setCounters(std::shared_ptr<Stats::AudioFlowCounters>) override {}
};

class NoMicrophone final : public MicrophoneSink
{
public:
    bool start(const QString &) override { return false; }
    State state() const override { return State::Stopped; }
    bool consumerActive() const override { return false; }
    void write(const QByteArray &) override {}
};

class NoCamera final : public CameraSink
{
public:
    bool start(const QString &, uint32_t, uint32_t, uint32_t, const QString &) override
    {
        // A failed start() says why through error() (MediaEndpoints.h); an idle endpoint has no error.
        m_error = QStringLiteral("Camera sharing is not available when the remote computer is a Mac.");
        return false;
    }
    void writeMjpeg(const QByteArray &) override {}
    bool captureRequested() const override { return false; }
    bool ready() const override { return false; }
    QString error() const override { return m_error; }
    bool consumerActive() const override { return false; }

private:
    QString m_error;
};
}

std::unique_ptr<AudioPlaybackSource> createAudioPlaybackSource()
{
    return std::make_unique<NoPlayback>();
}
void stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource>) {}
bool waitForAudioStops(int)
{
    return true;
}
std::unique_ptr<MicrophoneSink> createMicrophoneSink()
{
    return std::make_unique<NoMicrophone>();
}
std::unique_ptr<CameraSink> createCameraSink()
{
    return std::make_unique<NoCamera>();
}
}
