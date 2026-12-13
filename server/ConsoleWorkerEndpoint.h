// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once
#include "ConsoleMicrophoneWire.h"
#include "ConsoleCameraWire.h"

#include <memory>

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include "ConsoleHandoff.h"
#include "ConsoleWorkerWatchdog.h"
#include "WorkerSocketBinding.h"
#include <functional>
#include <QJsonObject>
#include "ConsoleWorkerWire.h"

class QLocalServer;
class QLocalSocket;
class ConsoleWorkerEndpointHardeningTest;

namespace KRdp
{
/**
 * Broker-side endpoint for one greeter or desktop capture worker.
 *
 * The caller supplies an unguessable per-launch token and a socket pathname in
 * that worker's runtime directory. A connection cannot send a frame or accept
 * input until its Hello matches both the selected logind session and token.
 */
class ConsoleWorkerEndpoint : public QObject
{
    Q_OBJECT

public:
    explicit ConsoleWorkerEndpoint(QObject *parent = nullptr);
    ~ConsoleWorkerEndpoint() override;

    /// Pre-authentication limits (AUD-C-9).
    static constexpr int AuthenticationTimeoutMs = 5000;
    static constexpr qsizetype MaxPreAuthenticationBytes = 64 * 1024;
    /// AUD-FIX8: encoder reports held between Hello and Ready (applied right after Ready).
    static constexpr qsizetype MaxEarlyReports = 64;

    bool listen(const QString &socketName, const ConsoleHandoff::Target &target, const QByteArray &token, QString *error = nullptr);
    /**
     * Wait for a worker the platform admits itself (macOS, where launchd starts it): no socket is created here.
     * \a launchName is what socketName() reports for this launch. The worker still has to send a Hello with
     * \a target's session id and uid and \a token.
     */
    bool expect(const QString &launchName, const ConsoleHandoff::Target &target, const QByteArray &token, QString *error = nullptr);
    /**
     * Take over a connected worker socket after expect(). The endpoint owns the descriptor from this call on,
     * also when it returns false (no launch expected, a worker already attached, or another user's process).
     * Call it on the endpoint's own thread (it creates and parents a QLocalSocket).
     */
    bool adopt(qintptr socketDescriptor);
    void close();
    bool ready() const;
    bool authenticated() const;
    /** Stop was requested but could not be delivered yet (worker not authenticated). */
    bool stopPending() const;
    void setAuthenticationTimeout(int milliseconds);
    QString socketName() const;
    ConsoleHandoff::Target target() const;

    void stopWorker();
    void requestKeyFrame();
    quint64 keyFrameRequests() const { return m_keyFrameRequests; } // asked for, whether or not a worker was there to hear it
    bool requestTopology();
    void sendInput(const ConsoleWorkerWire::Input &input);
    void setMedia(const ConsoleWorkerWire::Media &media);
    void reclaimConsole(quint64 generation);
    quint64 reclaimRequests() const { return m_reclaimRequests; } // asked for, whether or not a worker was there to hear it
    void setControlState(const ConsoleWorkerWire::ControlState &state);
    bool setPointerCapture(const QJsonObject &request);
    QJsonObject pointerState() const { return m_pointerState; }
    /** Authenticated demand, including before Ready when DPMS can block capture.
     * Latest desired state is sent when Hello authenticates. No input grant. */
    bool setDisplayPolicy(bool active, bool wakeEnabled, bool connected);
    bool setDisplayPolicy(bool active, bool wakeEnabled) { return setDisplayPolicy(active, wakeEnabled, active); }
    bool setVideoQuality(const ConsoleWorkerWire::VideoQuality &quality);
    /** AUD-FIX7: the controlling connection's codec, encoder settings and frame rate. */
    bool setEncoderConfig(const ConsoleWorkerWire::EncoderConfig &config);
    /** AUD-FIX7: the worker's own encoder probe (sent after Hello); nullopt until it arrives. */
    std::optional<ConsoleWorkerWire::EncoderCaps> encoderCaps() const
    {
        return m_encoderCaps;
    }
    /** AUD-FIX7: the worker's last reported process CPU time (ns), -1 = none yet. */
    qint64 workerCpuNs() const
    {
        return m_workerCpuNs;
    }
    /** Wire 18: the worker's latest host pointer; nullopt until one arrives. */
    std::optional<ConsoleWorkerWire::HostPointer> hostPointer() const { return m_hostPointer; }
    /** FIX-CURSOR: the worker's current cursor shape (latest Cursor record); nullopt until one arrives. */
    std::optional<ConsoleWorkerWire::CursorShape> cursorShape() const
    {
        return m_cursorShape;
    }
    bool setMicrophone(const ConsoleWorkerWire::MicrophonePolicy &policy);
    bool sendMicrophoneAudio(const ConsoleWorkerWire::MicrophoneAudio &audio);
    bool setCamera(const ConsoleWorkerWire::CameraPolicy &policy);
    bool setCameraFormat(const ConsoleWorkerWire::CameraFormat &format);
    bool sendCameraFrame(const ConsoleWorkerWire::CameraFrame &sample);
    bool resize(const ConsoleWorkerWire::Resize &request);
    bool position(const ConsoleWorkerWire::Position &request);
    bool positionBatch(const ConsoleWorkerWire::PositionBatch &request);
    bool managedFit(const ConsoleWorkerWire::ManagedFit &request);
    bool primary(const ConsoleWorkerWire::Primary &request);
    bool mixed(const ConsoleWorkerWire::Mixed &request);
    bool mixedCreate(const ConsoleWorkerWire::MixedCreate &request);
    bool physicalLayout(const ConsoleWorkerWire::PhysicalLayout &request);
    bool addVirtual(const ConsoleWorkerWire::AddVirtual &request);
    bool removeVirtual(const ConsoleWorkerWire::RemoveVirtual &request);
    /**
     * OPT-067 clipboard bridge. The latest policy is kept and sent once the worker is Ready (and again on every
     * change); an identical policy is not resent. Nothing about the clipboard crosses before Ready.
     */
    bool setClipboardPolicy(quint64 controlGeneration, bool hostToClient, bool clientToHost, bool locked, bool greeter, bool filesHostToClient = false,
                            bool filesClientToHost = false);
    std::optional<ConsoleWorkerWire::ClipboardPolicy> clipboardPolicy() const { return m_clipboardPolicy; }

    /**
     * OPT-055 wave 2: the watchdog check the endpoint's timer runs every HeartbeatIntervalMs once the worker has
     * authenticated. Public so tests can drive it with setWatchdogClock(); on a Hung verdict it logs, emits
     * workerUnresponsive() and drops the socket.
     */
    void watchdogTick();
    /// Off by default: only the Console broker enforces it (the Virtual broker's watchdog is a separate item). The
    /// worker sends heartbeats either way, and every endpoint accepts them.
    void setWatchdogEnabled(bool enabled) { m_watchdogEnabled = enabled; }
    /// Tests only: the monotonic clock (ms) the watchdog reads, and the timer period (0 = leave the timer off).
    void setWatchdogClock(std::function<qint64()> clock) { m_watchdogClock = std::move(clock); }
    void setWatchdogInterval(int milliseconds) { m_watchdogTimer.setInterval(milliseconds); }
    /** The client pasted: ask the worker for the host's text. Returns the request id, 0 = not sent (refused or backlogged). */
    quint64 requestClipboard(quint32 maxBytes = ConsoleWorkerWire::MaxClipboardBytes);
    /** OPT-072: the same for the host's image (PNG, at most \a maxBytes up to MaxClipboardImageBytes). */
    quint64 requestClipboardImage(quint32 maxBytes = ConsoleWorkerWire::MaxClipboardImageBytes);
    /** OPT-077: the same for the host's HTML (a UTF-8 document, at most \a maxBytes up to MaxClipboardHtmlBytes). */
    quint64 requestClipboardHtml(quint32 maxBytes = ConsoleWorkerWire::MaxClipboardHtmlBytes);
    /**
     * OPT-078 (wire 21): host-to-client files. requestClipboardFiles() asks the worker to walk the current file copy and send its
     * FileGroupDescriptorW (\a hugeFiles: the client negotiated files over 4 GiB; the worker skips such files otherwise). The answer
     * arrives as clipboardDataReceived() of kind Files. lockFiles/unlockFiles pin an offer while the client holds a clipboard lock,
     * readFile() asks for one range (returns the read id, 0 = refused: not ready, the policy does not allow files, too many reads in
     * flight, or a backlogged socket) and answers arrive as fileReadFinished(). cancelFiles(0) ends every offer's reads.
     */
    quint64 requestClipboardFiles(bool hugeFiles);
    bool lockFiles(quint64 seq, quint32 clipDataId);
    bool unlockFiles(quint32 clipDataId);
    quint64 readFile(quint64 seq, quint32 index, quint64 offset, quint32 length);
    bool cancelFiles(quint64 seq);
    /** Reads in flight at most (the broker's own window is far smaller). */
    static constexpr int MaxFileReads = 64;
    /**
     * OPT-078 phase 3 (wire 22): client-to-host files. offerPushFiles() hands the worker the client's FileGroupDescriptorW (\a hugeFiles: the
     * client negotiated files over 4 GiB; \a reserveBytes: ClipboardFileMinFreeBytes, 0 = the default rule) and returns the transfer's seq
     * (endpoint-wide, never reused; 0 = refused: not ready, the policy does not allow files client to host, a malformed descriptor, too many
     * transfers waiting). The worker's answer arrives as filePushReplied(); only after an accepted reply may pushFileData() send ranges
     * (in order, each answered by filePushAcked()). filePushStateChanged() carries progress and the end. cancelPushFiles(0) ends every transfer.
     */
    quint64 offerPushFiles(const QByteArray &descriptor, bool hugeFiles, quint64 reserveBytes);
    bool pushFileData(quint64 seq, quint32 index, quint64 offset, const QByteArray &data);
    bool cancelPushFiles(quint64 seq, ConsoleWorkerWire::FilePushCancelReason reason);
    /** Transfers offered and not yet finished, at most. */
    static constexpr int MaxPushOffers = 4;
    /** The most data records waiting in the socket (the broker's window is far smaller). */
    static constexpr qint64 MaxPushBacklogBytes = 16 * 1024 * 1024;
    /** The client copied \a text. Returns the set id, 0 = not sent. Ids are endpoint-wide and never reused. */
    quint64 setClipboard(quint64 controlGeneration, const QString &text);
    /** OPT-072: the client copied this PNG (already checked by the broker; the worker checks it again). */
    quint64 setClipboardImage(quint64 controlGeneration, const QByteArray &png);
    /** OPT-077: the client copied formatted text: \a html (a UTF-8 document, unwrapped by the broker) with its plain \a text (may be empty). */
    quint64 setClipboardRich(quint64 controlGeneration, const QString &text, const QByteArray &html);

Q_SIGNALS:
    void workerAuthenticated(const KRdp::ConsoleHandoff::Target &target);
    void workerReady(const KRdp::ConsoleHandoff::Target &target);
    void workerStopped();
    void frameReceived(const KRdp::VideoFrame &frame);
    void audioReceived(const KRdp::ConsoleWorkerWire::Audio &audio);
    void outputsReceived(const KRdp::ConsoleWorkerWire::Outputs &outputs);
    void topologyReceived(const KRdp::ConsoleWorkerWire::Topology &topology);
    void localTakeover(quint64 generation);
    /** OPT-055 wave 2: the authenticated worker was silent for \a silentMs (no record at all); its socket is already being dropped. */
    void workerUnresponsive(qint64 silentMs);
    /** Wire 17: the user's reclaim shortcut ended Replace at the worker (the broker reports deskInput). */
    void localReclaim(quint64 generation);
    /** M-8: the worker restored the host's screens because a host screen was added (wire 15). */
    void hostScreensChanged(quint64 generation);
    void resizeFinished(const KRdp::ConsoleWorkerWire::ResizeResult &result);
    void positionFinished(const KRdp::ConsoleWorkerWire::PositionResult &result);
    void positionBatchFinished(const KRdp::ConsoleWorkerWire::PositionBatchResult &result);
    void managedFitFinished(const KRdp::ConsoleWorkerWire::ManagedFitResult &result);
    void primaryFinished(const KRdp::ConsoleWorkerWire::PrimaryResult &result);
    void mixedFinished(const KRdp::ConsoleWorkerWire::MixedResult &result);
    void mixedCreateFinished(const KRdp::ConsoleWorkerWire::MixedCreateResult &result);
    void physicalLayoutFinished(const KRdp::ConsoleWorkerWire::PhysicalLayoutResult &result);
    void physicalLeaseReleased(const KRdp::ConsoleWorkerWire::PhysicalLeaseReleased &result);
    void addVirtualFinished(const KRdp::ConsoleWorkerWire::AddVirtualResult &result);
    void removeVirtualFinished(const KRdp::ConsoleWorkerWire::RemoveVirtualResult &result);
    void microphoneFinished(const KRdp::ConsoleWorkerWire::MicrophoneResult &result);
    void cameraFinished(const KRdp::ConsoleWorkerWire::CameraResult &result);
    void cameraDemand(const KRdp::ConsoleWorkerWire::CameraDemand &demand);
    void encoderCapsReceived(const KRdp::ConsoleWorkerWire::EncoderCaps &caps);
    void encoderReported(const KRdp::ConsoleWorkerWire::EncoderReport &report);
    /** STATS-S6: the worker's EncoderStats (only after Ready; one before Ready fails the worker). */
    void encoderStatsReceived(const KRdp::ConsoleWorkerWire::EncoderStats &stats);
    void chromaTimingReceived(const KRdp::ConsoleWorkerWire::ChromaTiming &timing);
    /** Wire 18 (OPT-071): where the host's pointer is now (also in hostPointer()). Console workers only; Virtual brokers ignore it. */
    void hostPointerReceived(const KRdp::ConsoleWorkerWire::HostPointer &pointer);
    /** FIX-CURSOR: the desktop's cursor shape changed (also in cursorShape()). */
    void pointerStateReceived(const QJsonObject &state);
    void cursorShapeReceived(const KRdp::ConsoleWorkerWire::CursorShape &shape);
    /** OPT-067: the host copied text, OPT-072 and/or an image (\a flags: ClipboardOfferText / ClipboardOfferImage; no contents). Only while the policy allows host to client, newest seq only. \a flags 0 (wire 23): nothing is offered any more; forwarded whatever the policy. */
    void clipboardOffered(quint64 seq, quint8 flags);
    /** OPT-067: the answer to a requestClipboard() id this endpoint issued and has not forgotten. */
    void clipboardDataReceived(const KRdp::ConsoleWorkerWire::ClipboardData &data);
    void clipboardSetFinished(const KRdp::ConsoleWorkerWire::ClipboardSetResult &result);
    /** OPT-078: the answer to a readFile() id this endpoint issued and has not forgotten. */
    void fileReadFinished(const KRdp::ConsoleWorkerWire::FileReadResult &result);
    /** OPT-078 phase 3: the worker's answer to an offerPushFiles() seq this endpoint issued and has not finished. */
    void filePushReplied(const KRdp::ConsoleWorkerWire::FilePushReply &reply);
    /** The worker wrote (or refused) one range of an accepted transfer. */
    void filePushAcked(const KRdp::ConsoleWorkerWire::FilePushAck &ack);
    /** Progress, the offer to the host clipboard, the end (Done or Failed) of a transfer this endpoint started. */
    void filePushStateChanged(const KRdp::ConsoleWorkerWire::FilePushState &state);
    /**
     * The worker's capture session ended because its encoder kept failing (an Error record tagged ConsoleWorkerWire::EncoderFailedError):
     * emitted just before protocolError(), so the owner can tell the client why (KRDPCTL `session-end`, reason `encoder-failed`).
     */
    void encoderFailed(const QString &reason);
    /** The worker is missing an operating-system permission (an Error record tagged ConsoleWorkerWire::PermissionMissingError): emitted just before protocolError(). */
    void permissionMissing(const QString &detail);
    void protocolError(const QString &message);
    /** The worker speaks another paired wire version; always followed by protocolError. */
    void versionMismatch(quint16 workerVersion);

private:
    friend class ::ConsoleWorkerEndpointHardeningTest;
    quint64 requestClipboardKind(quint32 maxBytes, ConsoleWorkerWire::ClipboardKind kind);
    void acceptConnection();
    void attachWorker(QLocalSocket *candidate);
    void readWorker();
    bool processRecords();
    void workerDisconnected();
    void send(ConsoleWorkerWire::Kind kind);
    void fail(const QString &message);
    void dropWorker();

    std::unique_ptr<QLocalServer> m_server;
    QPointer<QLocalSocket> m_worker;
    ConsoleWorkerWire::Deframer m_deframer;
    ConsoleWorkerWire::ControlState m_pointerControl;
    QJsonObject m_pointerState;
    ConsoleHandoff::Target m_target;
    QByteArray m_token;
    WorkerSocketBinding::Directory m_socketDirectory;
    QString m_socketName;
    bool m_authenticated = false;
    bool m_ready = false;
    bool m_stopRequested = false;
    quint64 m_keyFrameRequests = 0;
    quint64 m_reclaimRequests = 0;
    QTimer m_authenticationDeadline;
    ConsoleWorkerWatchdog m_watchdog;
    bool m_watchdogEnabled = false;
    QTimer m_watchdogTimer;
    std::function<qint64()> m_watchdogClock;
    qint64 watchdogNow() const;
    std::optional<ConsoleWorkerWire::EncoderCaps> m_encoderCaps;
    QVector<ConsoleWorkerWire::EncoderReport> m_earlyReports;
    qint64 m_workerCpuNs = -1;
    std::optional<ConsoleWorkerWire::CursorShape> m_cursorShape;
    std::optional<ConsoleWorkerWire::HostPointer> m_hostPointer;
    std::optional<ConsoleWorkerWire::DisplayPolicy> m_displayPolicy;
    // OPT-067. Ids are endpoint-wide so a late answer for an earlier client's request can never match a later one.
    std::optional<ConsoleWorkerWire::ClipboardPolicy> m_clipboardPolicy;
    quint64 m_clipboardRevision = 0;
    quint64 m_clipboardPolicySent = 0;
    quint64 m_clipboardOfferSeq = 0;
    quint64 m_nextClipboardId = 0;
    QHash<quint64, ConsoleWorkerWire::ClipboardKind> m_clipboardRequests; // request id -> the kind that was asked for
    QSet<quint64> m_clipboardSets;
    QHash<quint64, quint64> m_fileReads; // OPT-078: read id -> offer seq, in flight
    quint64 m_nextFileReadId = 0;
    QHash<quint64, bool> m_pushOffers; // OPT-078 phase 3: transfers started and not finished; the value: the worker accepted it
    quint64 m_nextPushSeq = 0;
};
}
