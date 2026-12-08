// SPDX-FileCopyrightText: 2023 Aleix Pol Gonzalez <aleix.pol_gonzalez@mercedes-benz.com>
//
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once

#include "CodecPolicy.h"
#include "CursorSample.h"
#include "VideoCodecSupport.h"
#include "krdp_export.h"

#include <QObject>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>

#include <memory>
#include <optional>

class QMimeData;

namespace KRdp
{
struct VideoFrame;

struct VirtualMonitor {
    QString name;
    QSize size;
    qreal dpr;
};

class KRDP_EXPORT AbstractSession : public QObject
{
    Q_OBJECT
public:
    AbstractSession();
    ~AbstractSession() override;

    /**
     * Properties have been initialised and we can start the session
     */
    virtual void start() = 0;

    /**
     * Whether this session's encoded stream is actually running.
     *
     * False while there is no stream at all, and while a screencast that was
     * closed (a DPMS wake re-adds every wl_output) is being recovered. A
     * session in that state silently drops every event handed to it, so the
     * multi-monitor input path picks a session for which this is true.
     */
    bool streamActive() const;
    void setStreamingEnabled(bool enable);
    void setVideoFrameRate(quint32 framerate);
    void setActiveStream(int stream);
    void setVirtualMonitor(const VirtualMonitor &vm);
    void setVideoQuality(quint8 quality);

    /**
     * The codec the connection negotiated (or expects): picks the encoder's chroma mode. Before
     * start() it is applied when the stream is created; on a running stream a change restarts the
     * encoded stream (restartStreamForCodecChange()), which opens with an IDR.
     */
    void setVideoCodec(VideoCodec codec);
    VideoCodec videoCodec() const;
    /**
     * AVC444: whether frames carry the chroma picture (the adaptive rung); a no-op for AVC420.
     */
    void setChromaEnabled(bool enabled);
    /**
     * AVC444: the aux (chroma) stream's timing policy (OPT-045b, design §10) - motion gap, at-rest
     * refresh delay and maximum gap before a forced refresh, all in ms. Applied to the stream right
     * away if one exists (PipeWireSession::stream() applies it at creation otherwise); a no-op against a KPipeWire
     * without AVC444.
     */
    void setChromaPolicy(const ChromaPolicy &policy);
    Q_SIGNAL void chromaTimingReported(const KRdp::ChromaTimingReport &report);
    /**
     * Whether the running encoder really produces the chroma stream: false for a 4:2:0 codec, for a
     * KPipeWire without AVC444, when h264_vaapi is unavailable, and after the encoder's mid-session
     * fallback (activeChromaModeChanged). Emitted on every encoder start and on a fallback.
     */
    Q_SIGNAL void chromaCapabilityChanged(bool capable);
    /**
     * The encoder cannot produce \a codec (a private codec this KPipeWire or GPU lacks); the
     * stream will run H.264. Emitted before the stream starts: connect directly and move the
     * connection off \a codec (VideoStream::privateCodecUnavailable()).
     */
    Q_SIGNAL void encoderUnavailable(KRdp::VideoCodec codec);
    /**
     * What the codec policy wants the encoder to run with (WS-E): the backend (applied as
     * KPipeWire's backend policy at the next start; a change on a running stream with the same
     * codec restarts it), the software HEVC/AV1 preset and target bitrate (applied live; a
     * change reopens that encoder: a short stall and a keyframe). Never called for a stock
     * client, which keeps KPipeWire's defaults.
     */
    void setEncoderSettings(const CodecPolicy::EncoderSettings &settings);
    /// The backend setEncoderSettings() chose; nullopt before (KPipeWire's HardwareFirst).
    std::optional<bool> encoderHardware() const;
    /**
     * The encoder of \a codec opened on the hardware (VA-API) or software backend: KPipeWire's
     * activeEncoderBackendChanged, emitted at each encoder start (not for "none").
     */
    Q_SIGNAL void encoderBackendReported(KRdp::VideoCodec codec, bool hardware);
    /**
     * KPipeWire's encoderFailed: the running encoder failed for good (OPT-055 K4.2). Never emitted by a
     * KPipeWire without that signal. A session that can restart its stream acts on it.
     */
    Q_SIGNAL void encoderFailureReported(const QString &reason);
    /**
     * Emitted just before error() when the session gives up because its encoder keeps failing, so the
     * owner can tell the client why (a KRDPCTL `session-end` record, reason `encoder-failed`).
     */
    Q_SIGNAL void encoderGaveUp(const QString &reason);
    /**
     * Emitted just before error() when the compositor withheld an interface the session needs
     * (zkde_screencast_unstable_v1 / org_kde_kwin_fake_input: no X-KDE-Wayland-Interfaces grant, a
     * login greeter). \a reason carries the remedy hint. The owner closes this session with a
     * KRDPCTL `session-end` reason `screencast-unavailable`; the process and listener stay up.
     */
    Q_SIGNAL void captureUnavailable(const QString &reason);
    /**
     * Re-create the capture stream after the display topology changed.
     *
     * The default implementation does nothing; sessions that can retarget an
     * output override it.
     */
    virtual void refreshDisplayConfiguration();

    /**
     * Ask the encoder for a fresh keyframe (the RDPGFX surface was just
     * re-created and has no reference picture).
     *
     * Sessions ask the encoder for a keyframe through
     * `PipeWireBaseEncodedStream::requestKeyFrame()` when the linked KPipeWire
     * has it, and otherwise restart their encoded stream (which always opens
     * with an IDR). The default implementation only logs.
     */
    virtual void requestKeyFrame();

    void requestStreamingEnable(QObject *requester);
    void requestStreamingDisable(QObject *requester);

    /**
     * Set the system's clipboard data.
     *
     * The data is provided by the remote RDP client.
     */
    virtual void setClipboardData(std::unique_ptr<QMimeData> data) = 0;

    /**
     * Send a new input event to the compositor.
     *
     * \param event The new event to send.
     */
    virtual void sendEvent(const std::shared_ptr<QEvent> &event) = 0;

    /**
     * Send an event whose pointer position is already in KWin-global
     * coordinates, i.e. relative to the origin of the whole compositor
     * workspace rather than to this session's own captured output.
     *
     * Used by the multi-monitor path, where the client sends one pointer
     * position for the whole workspace while each session only captures a
     * single output. The default implementation just forwards to sendEvent().
     *
     * \param event The new event to send.
     */
    virtual void sendGlobalEvent(const std::shared_ptr<QEvent> &event);

    /**
     * The index of the RDPGFX surface this session feeds.
     *
     * Stamped into every emitted VideoFrame so the video stream knows which
     * surface a frame belongs to. Always 0 unless MonitorMode is `multi`.
     *
     */
    void setMonitorIndex(int index);
    int monitorIndex() const;

    /**
     * The geometry of the captured output in KWin-global (logical) coordinates.
     *
     * The default implementation reports the session's own logical size at the
     * origin; sessions that capture a single output of a larger workspace
     * override it with that output's position.
     *
     * Meaningful only after started(); it may be empty while KWin re-adds its
     * outputs after a DPMS wake, so callers must check isEmpty(). Note also
     * that this is logical, not pixels: a surface's size is the capture size,
     * which is this scaled by the output's device pixel ratio.
     */
    virtual QRect outputGeometry() const;

    /**
     * Whether outputGeometry() is the captured output's real place in the
     * workspace yet.
     *
     * False only for a virtual-monitor session whose QScreen has not been
     * found yet: KWin places the requested output itself, so until the
     * matching screen shows up the geometry is a provisional (0,0) rect and
     * pointer input mapped through it would land on a physical monitor.
     */
    virtual bool outputGeometryResolved() const
    {
        return true;
    }

    /**
     * Map a position in this session's captured output, in capture PIXELS
     * (an RDP pointer position, or the screencast's cursor metadata), to
     * KWin-global logical coordinates: the space fake input's absolute
     * pointer motion takes and outputGeometry() lives in.
     *
     * This is exactly the arithmetic sendEvent() injects pointer motion
     * with - normalised over (pixelSize()-1), spanned over (logical size-1)
     * and offset by outputGeometry().topLeft() - so a caller that needs to
     * know where an injected move landed, or where a cursor sample sits, in
     * that space gets the same answer the compositor did.
     *
     * Meaningful only once pixelSize() and the logical size are known
     * (started()); before that the input is returned offset by the origin.
     */
    QPointF mapToGlobal(const QPointF &local) const;

    /**
     * The size of the captured stream in PIXELS, as the compositor reports it.
     *
     * This, not the logical geometry scaled by a device pixel ratio, is the
     * size every frame of this session actually has, and so the size its
     * RDPGFX surface must be created at: a fractional scale makes the derived
     * value disagree with this one by a pixel, and every frame is then dropped
     * for not matching its surface.
     *
     * Valid from started() onwards.
     */
    QSize pixelSize() const;

Q_SIGNALS:
    void started();
    void error();

    /**
     * Emitted whenever a new frame has been received.
     *
     * Received in this case means that the compositor has sent the data and it has
     * been encoded.
     */
    void frameReceived(const VideoFrame &frame);

    /**
     * Emitted whenever a new cursor update was received.
     *
     * These are separate from frames as RDP has a separate protocol for mouse
     * movement that is more performant than embedding things into the video
     * stream.
     */
    void cursorUpdate(const KRdp::CursorSample &cursor);

    /**
     * Emitted whenever the system's clipboard data changes.
     */
    void clipboardDataChanged(const QMimeData *data);

    /**
     * The KWin-global logical rect of this session's captured output changed.
     *
     * For a virtual output this is first known some time after start(), once
     * KWin has created and placed the output; see outputGeometryResolved().
     */
    void outputGeometryChanged(const QRect &geometry);

    /**
     * The virtual output requested from KWin never showed up as a QScreen
     * (5 s). Pointer input stays gated; the stream itself may still run.
     */
    void virtualOutputUnresolved();

    /**
     * streamActive() changed. True arrives later than started(): the encoded
     * stream reports itself active only once its produce thread runs, which is
     * when frames can actually flow.
     */
    void streamActiveChanged(bool active);

protected:
    QSize size() const;
    QSize logicalSize() const;
    bool streamingRequested() const;
    std::optional<VirtualMonitor> virtualMonitor() const;
    int activeStream() const;

    void setStarted(bool started);
    /**
     * Marks a session whose encoder lives in another process as active.  This
     * keeps broker-owned sessions on the same input gate as local capture
     * sessions without constructing an encoder in the broker.
     */
    void setExternalStreamActive(bool active);
    void setSize(QSize size);
    void setLogicalSize(QSize size);

    /// The stored encoder configuration, for a subclass that creates its encoder late.
    std::optional<quint32> requestedFrameRate() const;
    std::optional<quint8> requestedQuality() const;
    bool chromaEnabled() const;
    ChromaPolicy chromaPolicy() const;
    std::optional<CodecPolicy::EncoderSettings> requestedEncoderSettings() const;
    /// The backend the running encoder reported.
    void setRunningHardware(bool hardware);

    // Local encoder hooks. A session without one (the broker's proxy) keeps these defaults.
    virtual bool hasEncoder() const;
    virtual bool encoderActive() const;
    virtual void startEncoder();
    virtual void stopEncoder();
    // Called only when hasEncoder().
    virtual void applyVideoQuality(quint8 quality, bool changed);
    virtual void applyVideoFrameRate(quint32 framerate, bool changed);
    virtual void applyVideoCodec(VideoCodec codec, bool changed);
    virtual void applyEncoderSettings(const CodecPolicy::EncoderSettings &settings, bool backendChanged);
    virtual void applyChromaEnabled(bool enabled);
    virtual void applyChromaPolicy(const ChromaPolicy &policy);

    /**
     * Restart the encoded stream so a codec change (setVideoCodec()) takes effect on a stream that
     * is already running. The default implementation only logs; PlasmaScreencastV1Session restarts
     * through its existing deferred re-attach.
     */
    virtual void restartStreamForCodecChange();

    /**
     * setStreamingEnabled(true) on a session that already started: get the stopped encoder running
     * again. The default calls startEncoder().
     */
    virtual void resumeStreaming();

    /**
     * AUD-FIX12: the running encoded stream was reconfigured (frame rate, quality). The default
     * does nothing; PlasmaScreencastV1Session arms its EncoderWatchdog.
     */
    virtual void encoderReconfigured();

private:
    class Private;
    const std::unique_ptr<Private> d;
};

}
