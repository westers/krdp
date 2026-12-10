// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QSize>
#include <QString>

#include <functional>

#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include "VideoCodec.h"

namespace KRdp
{
/** One hardware VideoToolbox encoder: H.264 or HEVC, no frame reordering, Annex B output. */
class VtEncoder
{
public:
    struct Config {
        QSize size;
        int frameRate = 60;
        quint8 quality = 80;
        VideoCodec codec = VideoCodec::Avc420; ///< Avc420 or Hevc
    };
    /** Called on a VideoToolbox thread. Keyframes start with their parameter sets. Empty \a annexB: a picture was lost. */
    using Output = std::function<void(const QByteArray &annexB, bool keyFrame)>;

    VtEncoder() = default;
    virtual ~VtEncoder();
    VtEncoder(const VtEncoder &) = delete;
    VtEncoder &operator=(const VtEncoder &) = delete;

    virtual bool open(const Config &config, Output output, QString *error);
    virtual void close();
    virtual bool isOpen() const { return m_session != nullptr; }
    virtual Config config() const { return m_config; }

    /** \a image must have config().size. The first frame after open() is a keyframe. */
    virtual bool encode(CVPixelBufferRef image, qint64 timeUs);
    virtual void requestKeyFrame() { m_keyFrameWanted = true; }
    virtual void setQuality(quint8 quality);
    virtual void setFrameRate(int frameRate);
    /** Wait for every frame handed to encode() to reach the output. */
    void flush();

    /** The target bit rate for a size, rate and quality (0..100): 0.02 to 0.12 bits per pixel. */
    static int bitRate(QSize size, int frameRate, quint8 quality);

    /**
     * One encoder sample as Annex B: parameter sets in front of a keyframe, every NAL unit behind a start code. The length of
     * the sample's NAL length prefix is read from its format description. Empty when the sample cannot be converted.
     */
    static QByteArray toAnnexB(CMSampleBufferRef sample, bool hevc, bool keyFrame);
    /** False only when the sample says it depends on an earlier one (kCMSampleAttachmentKey_NotSync is true). */
    static bool isKeyFrameSample(CMSampleBufferRef sample);

protected:
    Config m_config; ///< also set by a test double

private:
    OSStatus setNumber(CFStringRef key, int value);
    OSStatus setProperty(CFStringRef key, CFTypeRef value);

    VTCompressionSessionRef m_session = nullptr;
    Output m_output;
    bool m_keyFrameWanted = false;
    bool m_sizeMismatchLogged = false;
};
}
