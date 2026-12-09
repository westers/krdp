// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "EncoderSupport.h"

#include "krdp_logging.h"

#include <VideoToolbox/VideoToolbox.h>

namespace KRdp
{
void selectVaapiDriver()
{
    // VA-API does not exist on macOS.
}

namespace EncoderSupport
{
namespace
{
bool hardwareEncoder(CMVideoCodecType type)
{
    const void *keys[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder};
    const void *values[] = {kCFBooleanTrue};
    CFDictionaryRef specification =
        CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    VTCompressionSessionRef session = nullptr;
    const OSStatus status = VTCompressionSessionCreate(nullptr, 1920, 1080, type, specification, nullptr, nullptr, nullptr, nullptr, &session);
    CFRelease(specification);
    if (session) {
        VTCompressionSessionInvalidate(session);
        CFRelease(session);
    }
    return status == noErr;
}
}

void applyProcessOverrides()
{
}

Probe probeUncached()
{
    Probe result;
    const bool avc = hardwareEncoder(kCMVideoCodecType_H264);
    const bool hevc = hardwareEncoder(kCMVideoCodecType_HEVC);
    result.encoders.avc.hardware = avc;
    result.encoders.hevc.hardware = hevc;
    // VideoToolbox changes the bit rate of a running session in place.
    const QString via = QStringLiteral("videotoolbox");
    if (avc) {
        result.avcHardwareVia = via;
        result.labels.hardware[0] = {via, {}, {}};
    }
    if (hevc) {
        result.hevcHardwareVia = via;
        result.labels.hardware[1] = {via, {}, {}};
    }
    result.renderNode = QStringLiteral("VideoToolbox");
    const QString override = qEnvironmentVariable("FARSIDE_ENCODERS");
    if (!override.isEmpty() && !applyOverride(result.encoders, override)) {
        qCWarning(KRDP) << "Ignoring an invalid FARSIDE_ENCODERS value:" << override;
    }
    return result;
}

const Probe &probe()
{
    static const Probe result = probeUncached();
    return result;
}
}
}
