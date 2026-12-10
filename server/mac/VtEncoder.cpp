// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "VtEncoder.h"

#include <QDebug>

#include <CoreMedia/CoreMedia.h>

#include <algorithm>
#include <atomic>
#include <utility>

namespace KRdp
{
namespace
{
const QByteArray StartCode = QByteArray::fromRawData("\0\0\0\1", 4);
}

bool VtEncoder::isKeyFrameSample(CMSampleBufferRef sample)
{
    const CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (!attachments || CFArrayGetCount(attachments) == 0) return true;
    const auto first = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(attachments, 0));
    // The key is present on dependent frames only, but only its value says so: "NotSync = false" is still a sync sample.
    const CFTypeRef notSync = CFDictionaryGetValue(first, kCMSampleAttachmentKey_NotSync);
    if (!notSync || CFGetTypeID(notSync) != CFBooleanGetTypeID()) return true;
    return !CFBooleanGetValue(static_cast<CFBooleanRef>(notSync));
}

QByteArray VtEncoder::toAnnexB(CMSampleBufferRef sample, bool hevc, bool keyFrame)
{
    QByteArray result;
    const CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
    if (!format) return {};
    int nalHeader = 0; // the length prefix of every NAL unit in the sample: 1, 2 or 4 bytes, as the format says
    size_t count = 0;
    const auto read = [format, hevc, &nalHeader](size_t index, const uint8_t **set, size_t *size, size_t *total) {
        return hevc ? CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, index, set, size, total, &nalHeader)
                    : CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, index, set, size, total, &nalHeader);
    };
    if (read(0, nullptr, nullptr, &count) != noErr || nalHeader < 1 || nalHeader > 4) return {};
    if (keyFrame) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t *set = nullptr;
            size_t size = 0;
            if (read(i, &set, &size, nullptr) != noErr) return {};
            result += StartCode;
            result.append(reinterpret_cast<const char *>(set), qsizetype(size));
        }
    }
    const CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    const size_t total = block ? CMBlockBufferGetDataLength(block) : 0;
    QByteArray data(qsizetype(total), Qt::Uninitialized);
    if (!total || CMBlockBufferCopyDataBytes(block, 0, total, data.data()) != kCMBlockBufferNoErr) return {};
    qsizetype offset = 0;
    while (offset + nalHeader <= data.size()) {
        quint32 length = 0;
        for (int i = 0; i < nalHeader; ++i) length = (length << 8) | quint8(data[offset + i]);
        offset += nalHeader;
        if (length == 0 || qsizetype(length) > data.size() - offset) return {}; // empty or overlong unit: not what the format says
        result += StartCode;
        result.append(data.constData() + offset, qsizetype(length));
        offset += qsizetype(length);
    }
    return offset == data.size() ? result : QByteArray(); // bytes left over: the sample is not what the format says
}

VtEncoder::~VtEncoder()
{
    close();
}

int VtEncoder::bitRate(QSize size, int frameRate, quint8 quality)
{
    const double bitsPerPixel = 0.02 + 0.10 * std::min<int>(quality, 100) / 100.0;
    const double rate = double(size.width()) * size.height() * std::max(frameRate, 1) * bitsPerPixel;
    return int(std::clamp(rate, 500000.0, 200000000.0));
}

OSStatus VtEncoder::setProperty(CFStringRef key, CFTypeRef value)
{
    if (!m_session) return kVTInvalidSessionErr;
    const OSStatus status = VTSessionSetProperty(m_session, key, value);
    if (status != noErr) qWarning().noquote() << "VideoToolbox refused" << QString::fromCFString(key) << "(status" << int(status) << ")";
    return status;
}

OSStatus VtEncoder::setNumber(CFStringRef key, int value)
{
    CFNumberRef number = CFNumberCreate(nullptr, kCFNumberIntType, &value);
    const OSStatus status = setProperty(key, number);
    CFRelease(number);
    return status;
}

bool VtEncoder::open(const Config &config, Output output, QString *error)
{
    close();
    const bool hevc = config.codec == VideoCodec::Hevc;
    if ((!hevc && config.codec != VideoCodec::Avc420) || config.size.isEmpty()) {
        if (error) *error = QStringLiteral("unsupported encoder configuration");
        return false;
    }
    const void *keys[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder};
    const void *values[] = {kCFBooleanTrue};
    CFDictionaryRef specification = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const OSStatus status = VTCompressionSessionCreate(nullptr, config.size.width(), config.size.height(),
                                                       hevc ? kCMVideoCodecType_HEVC : kCMVideoCodecType_H264, specification, nullptr,
                                                       nullptr, nullptr, nullptr, &m_session);
    CFRelease(specification);
    if (status != noErr) {
        m_session = nullptr;
        if (error) *error = QStringLiteral("VideoToolbox refused the encoder (status %1)").arg(int(status));
        return false;
    }
    m_config = config;
    m_output = std::move(output);
    m_sizeMismatchLogged = false;
    // Pictures are decoded in the order they are sent, so reordering must be off: no encoder that cannot do that is usable.
    if (setProperty(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse) != noErr) {
        close();
        if (error) *error = QStringLiteral("VideoToolbox cannot turn frame reordering off");
        return false;
    }
    // The rest tunes latency and quality: a refusal is logged by setProperty() and the encoder still works.
    setProperty(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    setProperty(kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue);
    setProperty(kVTCompressionPropertyKey_ProfileLevel, hevc ? kVTProfileLevel_HEVC_Main_AutoLevel : kVTProfileLevel_H264_High_AutoLevel);
    // Keyframes come on request (a new client, a lost frame), with a slow refresh behind them.
    setNumber(kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, 60);
    setNumber(kVTCompressionPropertyKey_ExpectedFrameRate, config.frameRate);
    setNumber(kVTCompressionPropertyKey_AverageBitRate, bitRate(config.size, config.frameRate, config.quality));
    VTCompressionSessionPrepareToEncodeFrames(m_session);
    m_keyFrameWanted = true;
    return true;
}

void VtEncoder::close()
{
    if (!m_session) return;
    VTCompressionSessionCompleteFrames(m_session, kCMTimeInvalid); // no output callback runs after this
    VTCompressionSessionInvalidate(m_session);
    CFRelease(m_session);
    m_session = nullptr;
    m_output = {};
}

bool VtEncoder::encode(CVPixelBufferRef image, qint64 timeUs)
{
    if (!m_session || !image) return false;
    if (CVPixelBufferGetWidth(image) != size_t(m_config.size.width()) || CVPixelBufferGetHeight(image) != size_t(m_config.size.height())) {
        if (!std::exchange(m_sizeMismatchLogged, true)) {
            qWarning() << "A picture of" << CVPixelBufferGetWidth(image) << "x" << CVPixelBufferGetHeight(image) << "does not fit the encoder's" << m_config.size;
        }
        return false;
    }
    CFDictionaryRef options = nullptr;
    if (m_keyFrameWanted) {
        const void *keys[] = {kVTEncodeFrameOptionKey_ForceKeyFrame};
        const void *values[] = {kCFBooleanTrue};
        options = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    }
    const bool hevc = m_config.codec == VideoCodec::Hevc;
    const Output output = m_output;
    const OSStatus status = VTCompressionSessionEncodeFrameWithOutputHandler(
        m_session, image, CMTimeMake(timeUs, 1000000), kCMTimeInvalid, options, nullptr,
        ^(OSStatus result, VTEncodeInfoFlags info, CMSampleBufferRef sample) {
            if (!output) return;
            if (result == noErr && !sample && (info & kVTEncodeInfo_FrameDropped)) return; // dropped on purpose: not a loss
            if (result != noErr || !sample) {
                output({}, false); // a lost picture: the next one would reference it
                return;
            }
            const bool key = isKeyFrameSample(sample);
            const QByteArray data = toAnnexB(sample, hevc, key);
            static std::atomic<bool> conversionLogged{false};
            if (data.isEmpty() && !conversionLogged.exchange(true)) qWarning() << "VideoToolbox produced a sample that is not what its format description says; the picture is dropped";
            output(data, data.isEmpty() ? false : key); // empty data: a sample that could not be converted
        });
    if (options) CFRelease(options);
    if (status != noErr) return false;
    m_keyFrameWanted = false;
    return true;
}

void VtEncoder::setQuality(quint8 quality)
{
    if (quality == m_config.quality) return;
    m_config.quality = quality;
    setNumber(kVTCompressionPropertyKey_AverageBitRate, bitRate(m_config.size, m_config.frameRate, m_config.quality));
}

void VtEncoder::setFrameRate(int frameRate)
{
    if (frameRate == m_config.frameRate) return;
    m_config.frameRate = frameRate;
    setNumber(kVTCompressionPropertyKey_ExpectedFrameRate, frameRate);
    setNumber(kVTCompressionPropertyKey_AverageBitRate, bitRate(m_config.size, m_config.frameRate, m_config.quality));
}

void VtEncoder::flush()
{
    if (m_session) VTCompressionSessionCompleteFrames(m_session, kCMTimeInvalid);
}
}
