// SPDX-FileCopyrightText: 2023 Aleix Pol Gonzalez <aleix.pol_gonzalez@mercedes-benz.com>
//
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include "PipeWireSession.h"

#include "StallPhase.h"
#include "krdp_logging.h"

#include <memory>

namespace KRdp
{
namespace
{
template<typename Stream>
void applyChromaModeIfSupported(Stream *stream, VideoCodec codec)
{
    if constexpr (requires(Stream *s) { s->setChromaMode(typename Stream::ChromaMode{}); }) {
        using Mode = typename Stream::ChromaMode;
        stream->setChromaMode(codec == VideoCodec::Avc444v2 ? Mode::Yuv444v2 : codec == VideoCodec::Avc444 ? Mode::Yuv444v1 : Mode::Yuv420);
    } else if (codec != VideoCodec::Avc420) {
        qCWarning(KRDP) << "This KPipeWire cannot encode 4:4:4; the connection negotiated" << VideoCodecSupport::codecName(codec) << "and will receive luma-only frames";
    }
}
template<typename Stream>
bool chromaModeMatches(Stream *stream, VideoCodec codec)
{
    if constexpr (requires(Stream *s) { s->chromaMode(); }) {
        using Mode = typename Stream::ChromaMode;
        const Mode wanted = codec == VideoCodec::Avc444v2 ? Mode::Yuv444v2 : codec == VideoCodec::Avc444 ? Mode::Yuv444v1 : Mode::Yuv420;
        return stream->chromaMode() == wanted;
    } else {
        return true;
    }
}
template<typename Stream>
void applyAuxEnabledIfSupported(Stream *stream, bool enabled)
{
    if constexpr (requires(Stream *s) { s->setAuxStreamEnabled(true); }) {
        stream->setAuxStreamEnabled(enabled);
    }
}
template<typename Stream>
void applyChromaPolicyIfSupported(Stream *stream, const ChromaPolicy &policy)
{
    if constexpr (requires(Stream *s) { s->setChromaPolicy(typename Stream::ChromaPolicy{}); }) {
        using Policy = typename Stream::ChromaPolicy;
        stream->setChromaPolicy(Policy{policy.motionGapMs, policy.restMs, policy.maxGapMs});
    }
}
template<typename Stream>
void applySoftwareSettingsIfSupported(Stream *stream, const CodecPolicy::EncoderSettings &settings)
{
    if constexpr (requires(Stream *s) {
                      s->setSoftwarePreset(Stream::SoftwarePreset::Efficient);
                      s->setTargetBitrate(quint32(0));
                  }) {
        using Preset = typename Stream::SoftwarePreset;
        const Preset preset = settings.preset == CodecPolicy::Preset::Fastest ? Preset::Fastest
            : settings.preset == CodecPolicy::Preset::Balanced               ? Preset::Balanced
                                                                              : Preset::Efficient;
        // KPipeWire ignores an unchanged value, and the hardware encoders ignore both.
        stream->setSoftwarePreset(preset);
        stream->setTargetBitrate(settings.targetKbps);
    }
    // AV1-Q: KPipeWire fe44b96 and older have no AV1 tile setting (one tile).
    if constexpr (requires(Stream *s) { s->setAv1Tiles(0); }) {
        stream->setAv1Tiles(settings.av1Tiles);
    }
}
template<typename Stream, typename Session>
void connectActiveBackendIfSupported(Stream *stream, Session *session)
{
    if constexpr (requires(Stream *s) { s->activeEncoderBackend(); }) {
        QObject::connect(stream, &Stream::activeEncoderBackendChanged, session, [session](typename Stream::EncoderBackend backend) {
            if (backend == Stream::EncoderBackend::None) {
                return; // stopped, or nothing could be opened (the stream reports that itself)
            }
            Q_EMIT session->encoderBackendReported(session->videoCodec(), backend == Stream::EncoderBackend::Hardware);
        });
    }
}
template<typename Stream, typename Session>
void connectEncoderFailedIfSupported(Stream *stream, Session *session)
{
    if constexpr (requires(Stream *s) { s->encoderFailed(QString()); }) {
        QObject::connect(stream, &Stream::encoderFailed, session, [session](const QString &reason) {
            Q_EMIT session->encoderFailureReported(reason);
        });
    }
}
template<typename Stream>
bool abandonProducerIfSupported(Stream *stream)
{
    if constexpr (requires(Stream *s) { s->abandonProducer(); }) {
        stream->abandonProducer();
        return true;
    } else {
        return false;
    }
}
template<typename Stream>
const char *activeChromaName(Stream *stream)
{
    if constexpr (requires(Stream *s) { s->activeChromaMode(); }) {
        using Mode = typename Stream::ChromaMode;
        switch (stream->activeChromaMode()) {
        case Mode::Yuv444v2:
            return "444v2";
        case Mode::Yuv444v1:
            return "444v1";
        default:
            return "420";
        }
    } else {
        return "420 (KPipeWire without AVC444)";
    }
}
template<typename Stream>
bool chromaActive(Stream *stream)
{
    if constexpr (requires(Stream *s) { s->activeChromaMode(); }) {
        return stream->activeChromaMode() != Stream::ChromaMode::Yuv420;
    } else {
        return false;
    }
}
template<typename Stream, typename Session>
void connectActiveChromaModeIfSupported(Stream *stream, Session *session)
{
    if constexpr (requires(Stream *s) { s->activeChromaMode(); }) {
        // Once at start and on the encoder's mid-session fallback to 4:2:0 (SPS mismatch): the
        // "Encoder running" line from onStreamActiveChanged() would otherwise stay wrong all session.
        auto wasChroma = std::make_shared<bool>(false);
        QObject::connect(stream, &Stream::activeChromaModeChanged, session, [session, stream, wasChroma](typename Stream::ChromaMode mode) {
            // Info only for a real downgrade (4:4:4 -> 4:2:0); the start-up report is in the "Encoder running" line.
            const bool downgrade = *wasChroma && mode == Stream::ChromaMode::Yuv420;
            *wasChroma = mode != Stream::ChromaMode::Yuv420;
            if (downgrade) {
                qCInfo(KRDP) << "Encoder chroma mode:" << activeChromaName(stream) << "(fell back to 4:2:0)";
            } else {
                qCDebug(KRDP) << "Encoder chroma mode:" << activeChromaName(stream);
            }
            Q_EMIT session->chromaCapabilityChanged(mode != Stream::ChromaMode::Yuv420);
        });
    }
}
template<typename Stream, typename Session>
void connectChromaTimingIfSupported(Stream *stream, Session *session)
{
    if constexpr (requires { typename Stream::ChromaTiming; }) {
        QObject::connect(stream, &Stream::chromaTimingReported, session, [session](const typename Stream::ChromaTiming &t) {
            ChromaTimingReport r;
            r.frames = t.frames;
            r.auxSent = t.auxSent;
            r.auxSkippedMotion = t.auxSkippedMotion;
            r.auxRestRefresh = t.auxRestRefresh;
            if constexpr (requires { t.auxMaxGap; }) r.auxMaxGap = t.auxMaxGap;
            r.rewriteFailures = t.rewriteFailures;
            r.splitVariant = QString::fromLatin1(t.splitVariant);
            r.downloadAvg = t.downloadAvg;
            r.downloadMax = t.downloadMax;
            r.splitAvg = t.splitAvg;
            r.splitMax = t.splitMax;
            r.uploadAvg = t.uploadAvg;
            r.uploadMax = t.uploadMax;
            r.encodeMainAvg = t.encodeMainAvg;
            r.encodeMainMax = t.encodeMainMax;
            r.encodeAuxAvg = t.encodeAuxAvg;
            r.encodeAuxMax = t.encodeAuxMax;
            r.downloadMin = t.downloadMin;
            r.splitMin = t.splitMin;
            r.uploadMin = t.uploadMin;
            r.encodeMainMin = t.encodeMainMin;
            r.encodeAuxMin = t.encodeAuxMin;
            Q_EMIT session->chromaTimingReported(r);
        });
    }
}
}

PipeWireSession::PipeWireSession() = default;

PipeWireSession::~PipeWireSession()
{
    StallPhase stallPhase("~AbstractSession");
    if (m_encodedStream) {
        m_encodedStream->stop();
    }
}

bool PipeWireSession::hasEncoder() const
{
    return bool(m_encodedStream);
}

bool PipeWireSession::encoderActive() const
{
    return m_encodedStream && m_encodedStream->isActive();
}

void PipeWireSession::startEncoder()
{
    m_encodedStream->start();
}

void PipeWireSession::stopEncoder()
{
    m_encodedStream->stop();
}

void PipeWireSession::applyVideoQuality(quint8 quality, bool changed)
{
    m_encodedStream->setQuality(quality);
    if (changed) {
        encoderReconfigured(); // a VA-API encoder reopens at the new QP
    }
}

void PipeWireSession::applyVideoFrameRate(quint32 framerate, bool changed)
{
    if (changed) {
        encoderReconfigured(); // KPipeWire renegotiates the PipeWire stream
    }
    m_encodedStream->setMaxFramerate({framerate, 1});
    // this buffers 1 second of frames and drops after that
    m_encodedStream->setMaxPendingFrames(framerate);
}

void PipeWireSession::applyVideoCodec(VideoCodec codec, bool changed)
{
    if (!changed && chromaModeMatches(m_encodedStream.get(), codec)) {
        return;
    }
    applyChromaModeIfSupported(m_encodedStream.get(), codec);
    if (m_encodedStream->isActive()) {
        qCInfo(KRDP) << "Codec changed to" << VideoCodecSupport::codecName(codec) << "on a running stream; restarting the encoder";
        restartStreamForCodecChange();
    }
}

void PipeWireSession::applyEncoderSettings(const CodecPolicy::EncoderSettings &settings, bool backendChanged)
{
    applySoftwareSettingsIfSupported(m_encodedStream.get(), settings);
    if (backendChanged && m_encodedStream->isActive()) {
        // Same codec, other backend: the backend policy applies from the next start. (With a
        // codec change as well, the second restart request joins the first.)
        qCInfo(KRDP) << "Encoder backend changed to" << (settings.hardware ? "hardware" : "software") << "on a running stream; restarting the encoder";
        restartStreamForCodecChange();
    }
}

void PipeWireSession::applyChromaEnabled(bool enabled)
{
    applyAuxEnabledIfSupported(m_encodedStream.get(), enabled);
}

void PipeWireSession::applyChromaPolicy(const ChromaPolicy &policy)
{
    applyChromaPolicyIfSupported(m_encodedStream.get(), policy);
}

void PipeWireSession::resumeStreaming()
{
    if (m_encodedStream->nodeId() == 0 && !m_encodedStream->isActive()) {
        // KPipeWire cleared the node when the stopped producer ended; start() would only log.
        qCWarning(KRDP) << "Cannot resume streaming: the stopped stream has no node to attach";
        Q_EMIT error();
        return;
    }
    m_encodedStream->start();
}

PipeWireEncodedStream *PipeWireSession::stream()
{
    if (!m_encodedStream) {
        m_encodedStream = std::make_unique<PipeWireEncodedStream>();
        connect(m_encodedStream.get(), &PipeWireEncodedStream::activeChanged, this, &PipeWireSession::onStreamActiveChanged);
        if (const auto frameRate = requestedFrameRate()) {
            m_encodedStream->setMaxFramerate({*frameRate, 1});
        }
        if (const auto quality = requestedQuality()) {
            m_encodedStream->setQuality(*quality);
        }
        applyChromaModeIfSupported(m_encodedStream.get(), videoCodec());
        applyAuxEnabledIfSupported(m_encodedStream.get(), chromaEnabled());
        applyChromaPolicyIfSupported(m_encodedStream.get(), chromaPolicy());
        if (const auto settings = requestedEncoderSettings()) {
            applySoftwareSettingsIfSupported(m_encodedStream.get(), *settings);
        }
        connectChromaTimingIfSupported(m_encodedStream.get(), this);
        connectActiveChromaModeIfSupported(m_encodedStream.get(), this);
        connectActiveBackendIfSupported(m_encodedStream.get(), this);
        connectEncoderFailedIfSupported(m_encodedStream.get(), this);
        // Connected here, not in the constructor: owners that connected earlier still run first.
        connect(this, &AbstractSession::encoderBackendReported, this, [this](VideoCodec, bool hardware) {
            setRunningHardware(hardware);
        });
    }
    return m_encodedStream.get();
}

bool PipeWireSession::abandonStreamProducer()
{
    return m_encodedStream && abandonProducerIfSupported(m_encodedStream.get());
}

void PipeWireSession::onStreamActiveChanged(bool active)
{
    if (active) {
        qCInfo(KRDP) << "Encoder running: codec" << VideoCodecSupport::codecName(videoCodec()) << "chroma" << activeChromaName(m_encodedStream.get());
        Q_EMIT chromaCapabilityChanged(chromaActive(m_encodedStream.get()));
    }
    Q_EMIT streamActiveChanged(active);
}
}
