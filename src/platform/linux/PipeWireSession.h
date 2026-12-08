// SPDX-FileCopyrightText: 2023 Aleix Pol Gonzalez <aleix.pol_gonzalez@mercedes-benz.com>
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "AbstractSession.h"
#include "krdp_export.h"

#include <PipeWireEncodedStream>
#include <PipeWireSourceStream>

namespace KRdp
{
/** \a cursor is a PipeWireCursor; a template so that `visible` is optional (stock KPipeWire lacks it). */
template<typename Cursor>
CursorSample toCursorSample(const Cursor &cursor)
{
    CursorSample sample{cursor.position, cursor.hotspot, cursor.texture};
    if constexpr (requires { cursor.visible; }) {
        sample.visible = cursor.visible;
    }
    return sample;
}

/** An AbstractSession whose encoder is a local KPipeWire PipeWireEncodedStream. */
class KRDP_EXPORT PipeWireSession : public AbstractSession
{
    Q_OBJECT
public:
    PipeWireSession();
    ~PipeWireSession() override;

protected:
    PipeWireEncodedStream *stream();
    /// Gives up the stream's producer without waiting for its thread (K4.3); false without that API.
    bool abandonStreamProducer();

    bool hasEncoder() const override;
    bool encoderActive() const override;
    void startEncoder() override;
    void stopEncoder() override;
    void applyVideoQuality(quint8 quality, bool changed) override;
    void applyVideoFrameRate(quint32 framerate, bool changed) override;
    void applyVideoCodec(VideoCodec codec, bool changed) override;
    void applyEncoderSettings(const CodecPolicy::EncoderSettings &settings, bool backendChanged) override;
    void applyChromaEnabled(bool enabled) override;
    void applyChromaPolicy(const ChromaPolicy &policy) override;
    /// Starts the stopped stream again; one with no node reports error(), since start() would
    /// only log and the picture would freeze with the connection up.
    void resumeStreaming() override;

private:
    // Re-emits streamActiveChanged, logs the encoder line, and reports the chroma capability.
    Q_SLOT void onStreamActiveChanged(bool active);

    std::unique_ptr<PipeWireEncodedStream> m_encodedStream;
};
}
