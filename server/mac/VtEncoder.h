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
    ~VtEncoder();
    VtEncoder(const VtEncoder &) = delete;
    VtEncoder &operator=(const VtEncoder &) = delete;

    bool open(const Config &config, Output output, QString *error);
    void close();
    bool isOpen() const { return m_session != nullptr; }
    Config config() const { return m_config; }

    /** \a image must have config().size. The first frame after open() is a keyframe. */
    bool encode(CVPixelBufferRef image, qint64 timeUs);
    void requestKeyFrame() { m_keyFrameWanted = true; }
    void setQuality(quint8 quality);
    void setFrameRate(int frameRate);
    /** Wait for every frame handed to encode() to reach the output. */
    void flush();

    /** The target bit rate for a size, rate and quality (0..100): 0.02 to 0.12 bits per pixel. */
    static int bitRate(QSize size, int frameRate, quint8 quality);

private:
    void setNumber(CFStringRef key, int value);

    VTCompressionSessionRef m_session = nullptr;
    Config m_config;
    Output m_output;
    bool m_keyFrameWanted = false;
};
}
