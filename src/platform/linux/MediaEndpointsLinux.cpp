// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "PipeWireAudioPlayback.h"
#include "PipeWireCamera.h"
#include "PipeWireMicrophone.h"

namespace KRdp::Platform
{
std::unique_ptr<AudioPlaybackSource> createAudioPlaybackSource()
{
    return std::make_unique<PipeWireAudioPlayback>();
}

void stopAudioPlaybackSource(std::unique_ptr<AudioPlaybackSource> source)
{
    // Every source in a Linux process comes from the factory above.
    PipeWireAudioPlayback::stopAsync(std::unique_ptr<PipeWireAudioPlayback>(static_cast<PipeWireAudioPlayback *>(source.release())));
}

bool waitForAudioStops(int msecs)
{
    return PipeWireAudioPlayback::waitForPendingStops(msecs);
}

std::unique_ptr<MicrophoneSink> createMicrophoneSink()
{
    return std::make_unique<PipeWireMicrophone>();
}

std::unique_ptr<CameraSink> createCameraSink()
{
    return std::make_unique<PipeWireCamera>();
}
}
