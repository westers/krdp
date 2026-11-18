// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once
#include "VirtualSessionControl.h"
#include "ClipboardFilePacing.h"
#include "ConsoleClipboardPolicy.h"
#include "ClientFileRelay.h"
#include "HostFileRelay.h"
#include "ConsoleWorkerEndpoint.h"
#include "ConsoleWorkerSession.h"
#include "RemoteTopologyProtocol.h"
#include "VirtualStockClient.h"
#include "VideoCodecHost.h"
#include "WorkerCodecBridge.h"
#include "BrokerUserSettings.h"
#include <RdpConnection.h>
#include <memory>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>

namespace KRdp
{
/** One authenticated RDP transport attached to a managed desktop.
 * Construct before RdpConnection's queued initialization. Host owns control,
 * a global monotonic worker-control sequence and endpoint resolution. Its
 * VirtualSessionControl release hook MUST call revoke() for the named client
 * before returning (including a stop requested by another owner transport).
 * Does not create desktops or install a listener. It advertises KRDPCTL capabilities (sendCapabilities()).
 */
class VirtualSessionTransport : public QObject
{
public:
    using Resolve = std::function<ConsoleWorkerEndpoint *(const VirtualSessionRegistry::Handle &)>;
    using ResolveTopology = std::function<std::optional<RemoteTopologyCatalog::Snapshot>(const VirtualSessionRegistry::Handle &)>;
    VirtualSessionTransport(quint64 client, RdpConnection *connection, VirtualSessionControl &control,
                            Resolve resolve, quint64 &controlSequence, QObject *parent = nullptr);
    ~VirtualSessionTransport() override;
    QJsonObject request(const QJsonObject &record);
    void setTopologyResolver(ResolveTopology resolve) { m_topologyResolve = std::move(resolve); }
    void revoke();
    void unavailable();
    /** AUD-D4: VirtualStockClientPolicy for the authenticated uid; unset means attach-or-create. */
    using StockPolicy = std::function<VirtualStockClient::Policy(quint32)>;
    void setStockClientPolicy(StockPolicy policy) { m_stockPolicy = std::move(policy); }
    /** Another connection of this user took this one's desktop over: close with the standard code. */
    void displaced();
    /**
     * AUD-FIX7: offer the codec policy (`capabilities.video`, `codec`) with \a host's encoders and
     * SoftwareEncoding. Unset: AVC only, no `video` group (the pre-AUD-FIX7 answer). Call before
     * the client authenticates.
     */
    void setVideoCodecHost(const VideoCodecHost &host);
    void setVideoQualityPolicy(quint8 cap, bool adaptive);
    void setAudioPriorityDefault(bool enabled) { m_audioPriorityDefault = enabled; }
    void setUserSettingsReader(BrokerUserSettings::Reader reader) { m_userSettingsReader = std::move(reader); }
    void setCameraLoopbackDevice(const QString &device) { m_cameraLoopbackDevice = device; }
    /** OPT-067: the administrator's ClipboardDirection; the planner narrows it by state. Call before the client authenticates. */
    void setClipboardDirection(ConsoleClipboardPolicy::Direction direction);
    /** OPT-078: the host owner's ClipboardFiles and ClipboardFileMaxRate. Call before the client authenticates (the capability flags are exchanged once). */
    void setClipboardFiles(ConsoleClipboardPolicy::Direction direction, const ClipboardFilePacing::Ceiling &ceiling);
    /** OPT-078 phase 3: ClipboardFileMinFreeBytes (0 = 5% of the filesystem, at least 2 GiB and at most 8 GiB). */
    void setClipboardFileMinFreeBytes(quint64 bytes) { m_clipboardFileMinFree = bytes; }

private:
    friend class VirtualSessionTransportTest;
    // Private identity seam for socket-free tests; production callers use only
    // RdpConnection's authenticated PAM identity, never record-supplied identity.
    QJsonObject request(const QJsonObject &record, std::optional<quint32> uid);
    void deliverControlRecord(const QJsonObject &record, std::optional<quint32> uid);
    /** KRDPCTL v2: a record to the client, echoing its request's `id` as `requestId`. */
    void sendReply(const QJsonObject &record);
    /** An unsolicited record (a device push) to the client. */
    void pushRecord(const QJsonObject &record);
    /** Test seam: sees each pushRecord() (a detached test connection drops them). */
    std::function<void(const QJsonObject &)> m_recordPushed;
    /** KRDPCTL v2: `capabilities`, once, to an authenticated client that opened KRDPCTL. */
    void sendCapabilities();
    bool m_capabilitiesSent = false;
    // KRDPCTL v2: the requestId of the record deliverControlRecord() is handling, and of the
    // `device` request whose microphone start the worker has yet to acknowledge.
    QString m_replyRequestId;
    QString m_microphoneRequestId;
    QString m_cameraRequestId;
    bool bind();
    bool bind(std::optional<quint32> uid);
    bool activateBinding(const VirtualSessionRegistry::Handle &handle, QPointer<ConsoleWorkerEndpoint> endpoint);
    bool activateBinding(const VirtualSessionRegistry::Handle &handle, QPointer<ConsoleWorkerEndpoint> endpoint, std::optional<quint32> uid);
    // --- AUD-D4: stock RDP clients (no `virtual-session` record) ---
    /** After authentication: bind now without KRDPCTL, or after the 3 s first-record gate with it. */
    void startStockGate(bool controlChannel, std::optional<quint32> uid);
    /** The broker picks the desktop: the most recently used one, or a new one (VirtualStockClientPolicy). */
    void stockClientBind(std::optional<quint32> uid);
    void stockResult(const VirtualSessionControl::StockResult &result, std::optional<quint32> uid);
    void stockWaitTick();
    void stockAttached(std::optional<quint32> uid);
    void refuseStockClient(VirtualStockClient::Refusal refusal);
    StockPolicy m_stockPolicy;
    QTimer m_stockGate;
    QTimer m_stockWait;
    QElapsedTimer m_stockWaitAge;
    int m_stockWaitLimitMs = 60000;
    QString m_stockSession;
    std::optional<quint32> m_stockUid;
    bool m_stockStarted = false;
    bool m_virtualSessionSeen = false;
    /** Test seam: the client's standard monitor data (a detached test connection has none). */
    std::function<ClientDisplay::Info()> m_clientDisplayInfo;
    /** Test seam: sees each standard error code the connection is closed with. */
    std::function<void(quint32)> m_refused;
    // --- MS-RDPEDISP: a standard client's window resize ---
    void displayLayout(const QList<VideoMonitor> &monitors, std::optional<quint32> uid);
    /** Resize a one-output desktop to the latest requested size, once no other resize is pending. */
    void applyDisplayLayout(std::optional<quint32> uid);
    std::optional<QSize> m_displaySize;
    bool m_resizeFromDisplay = false;
    quint64 m_displayResizes = 0;
    // --- OPT-067 text clipboard bridge (the desktop's owner only; there is no greeter and no foreign viewer) ---
    /** Plan the clipboard directions from the binding and push them to the connection and the worker. */
    void syncClipboard(std::optional<quint32> uid);
    void resetClipboard();
    std::optional<quint32> m_clipboardUid; // the identity the current plan was made for
    ConsoleClipboardPolicy::Direction m_clipboardDirection = ConsoleClipboardPolicy::Direction::Both;
    ConsoleClipboardPolicy::Direction m_clipboardFiles = ConsoleClipboardPolicy::Direction::Both; // OPT-078
    ClipboardFilePacing::Ceiling m_clipboardFileCeiling;
    HostFileRelay m_fileRelay;
    ClientFileRelay m_clientFileRelay; // OPT-078 phase 3
    quint64 m_clipboardFileMinFree = 0;
    std::optional<ConsoleClipboardPolicy::Plan> m_clipboardPlan;
    QHash<quint64, quint64> m_clipboardRequests; // endpoint request id -> the connection's Clipboard request id
    bool attachmentMatches(const VirtualSessionRegistry::Handle &handle) const;
    bool authorized() const;
    bool authorized(std::optional<quint32> uid) const;
    quint8 effectiveQualityCap() const;
    bool forwardVideoQuality(quint64 generation, quint8 quality, std::optional<quint32> uid);
    bool syncDisplayPolicy(quint64 generation, std::optional<quint32> uid);
    void restoreFixedVideoQuality(std::optional<quint32> uid);
    QJsonObject requestResize(const QJsonObject &, std::optional<quint32> uid);
    QJsonObject resizeResult(const ConsoleWorkerWire::ResizeResult &, std::optional<quint32> uid);
    QJsonObject topologyFrame(const VideoFrame &, std::optional<quint32> uid);
    QJsonObject topologyPreview(const QJsonObject &, std::optional<quint32> uid);
    QJsonObject topologyFitPreview(const QJsonObject &, std::optional<quint32> uid);
    QJsonObject topologyCommit(const QJsonObject &, std::optional<quint32> uid);
    QJsonObject positionResult(const ConsoleWorkerWire::PositionResult &, std::optional<quint32> uid, bool batch = false);
    QJsonObject addVirtualResult(const ConsoleWorkerWire::AddVirtualResult &, std::optional<quint32> uid);
    QJsonObject removeVirtualResult(const ConsoleWorkerWire::RemoveVirtualResult &, std::optional<quint32> uid);
    QJsonObject topologyResizeResult(const ConsoleWorkerWire::ResizeResult &, std::optional<quint32> uid);
    void clearPosition();
    void clearAdd();
    void clearRemove();
    void clearTopologyResize();
    void clearTopology();
    void clearResize();
    void stopMicrophone();
    void stopMicrophone(std::optional<quint32> uid);
    void stopCamera();
    QJsonObject cameraResult(const ConsoleWorkerWire::CameraResult &, std::optional<quint32> uid);
    QJsonObject cameraTimeout();
    QJsonObject microphoneResult(const ConsoleWorkerWire::MicrophoneResult &, std::optional<quint32> uid);
    QJsonObject microphoneTimeout();
    void pumpMicrophone();
    bool forwardMicrophone(const QByteArray &pcm, std::optional<quint32> uid);
    QJsonObject deviceReply(MediaDevice device, const DeviceStatus &status) const;
    DeviceStatus deviceStatus(MediaDevice device) const;
    /**
     * StandardClientMedia (DEVICES-DESIGN.md §1) for the session's client once
     * it is bound, if it never spoke KRDPCTL (no `device` record, no other
     * known record): playback if it joined RDPSND, the microphone if it has
     * DRDYNVC (its AUDIN accept is the consent). Never the camera.
     */
    void applyStandardMedia(std::optional<quint32> uid);
    /** Test seam: RdpConnection::standardMediaChannels() (a detached test connection joined nothing). */
    std::function<std::optional<RdpConnection::StandardMediaChannels>(RdpConnection *)> m_standardChannels;
    bool m_deviceRecordSeen = false;
    bool m_spokeKrdpctl = false;
    // AUD-FIX2 F2: a KRDPCTL v2 client (a record with a requestId, or any record type this
    // broker knows): it picks its desktop itself and is never bound by the stock-client rule.
    bool m_krdpctlClient = false;
    void noteKrdpctlClient();
    QTimer m_encoderEndClose; // closes the connection after `session-end` reason `encoder-failed` has been flushed
    bool m_encoderEnded = false; // the worker's encoder gave up; the worker's exit closes the connection
    QTimer m_displacedClose; // F4: closes a displaced KRDPCTL client after its `session-end`
    void closed();
    quint64 m_client;
    QPointer<RdpConnection> m_connection;
    QPointer<VirtualSessionControl> m_control;
    Resolve m_resolve;
    ResolveTopology m_topologyResolve;
    quint64 &m_sequence;
    QPointer<ConsoleWorkerEndpoint> m_endpoint;
    std::optional<VirtualSessionRegistry::Handle> m_handle;
    ConsoleWorkerSession m_session;
    std::optional<VideoCodecHost> m_videoHost;
    quint8 m_qualityCap = 80;
    BrokerUserSettings::Reader m_userSettingsReader;
    bool m_preferencesLoaded = false;
    bool m_userStandardMedia = true;
    void loadUserSettings(std::optional<quint32> uid);
    bool m_audioPriorityDefault = false;
    bool m_wakeDisplayOnConnect = true;
    ChromaPolicy m_chromaDefaults;
    bool m_adaptiveQuality = false;
    QString m_cameraLoopbackDevice;
    std::unique_ptr<WorkerCodecBridge> m_codec; // after m_session: destroyed first
    QVector<VideoMonitor> m_wireLayout;
    QList<QMetaObject::Connection> m_workerConnections;
    bool m_playback = false;
    bool m_silenceHost = false;
    bool m_externalMicrophone = false;
    bool m_externalCamera = false;
    bool m_microphoneReady = false;
    bool m_cameraReady = false;
    bool m_cameraInUse = false;
    bool m_revoking = false;
    bool m_mediaDispatch = false;
    quint64 m_controlGeneration = 0;
    quint64 m_nextMicrophoneId = 0;
    ConsoleWorkerWire::MicrophonePolicy m_microphonePolicy;
    quint64 m_nextCameraId = 0;
    ConsoleWorkerWire::CameraPolicy m_cameraPolicy;
    QTimer m_microphoneDeadline;
    QTimer m_cameraDeadline;
    QTimer m_microphonePump;
    QTimer m_resizeDeadline;
    QTimer m_topologyDeadline;
    QTimer m_positionDeadline;
    QTimer m_addDeadline;
    QTimer m_removeDeadline;
    QTimer m_topologyResizeDeadline;
    struct PendingPreview {
        QString id;
        QString token;
        QString generation;
        quint64 revision = 0;
        QString outputId;
        QString backendKey;
        RemoteTopologyDraft::Operation::Kind kind = RemoteTopologyDraft::Operation::Kind::Move;
        QPoint position;
        QSize pixels;
        qreal scale = 1.0;
        QVector<RemoteTopologyDraft::Operation> operations;
        QVector<ConsoleWorkerWire::PositionTarget> batchTargets;
        QVector<ConsoleWorkerWire::MixedOperation> mixedOperations;
        bool mixedCreate = false;
        bool managedFit = false;
        QVector<ConsoleWorkerWire::FitRelation> fitRelations;
        QVector<RemoteTopologyCatalog::Entry> before;
        QVector<RemoteTopologyCatalog::Entry> after;
        QElapsedTimer age;
    };
    std::optional<PendingPreview> m_preview;
    QString m_positionId;
    quint64 m_nextPositionId = 0;
    quint64 m_positionWorkerId = 0;
    quint64 m_positionBinding = 0;
    QString m_positionGeneration;
    quint64 m_positionRevision = 0;
    QString m_positionOutputId;
    QPoint m_positionTarget;
    QVector<RemoteTopologyCatalog::Entry> m_positionExpectedAfter;
    bool m_positionExpectedChange = false;
    bool m_positionBatch = false;
    QString m_addId;
    quint64 m_nextAddId = 0;
    quint64 m_addWorkerId = 0;
    quint64 m_addBinding = 0;
    QString m_addGeneration;
    quint64 m_addRevision = 0;
    QString m_addBackendKey;
    QVector<RemoteTopologyCatalog::Entry> m_addBefore;
    RemoteTopologyCatalog::Output m_addExpected;
    QString m_removeId;
    quint64 m_nextRemoveId = 0;
    quint64 m_removeWorkerId = 0;
    quint64 m_removeBinding = 0;
    QString m_removeGeneration;
    quint64 m_removeRevision = 0;
    QString m_removeBackendKey;
    QVector<RemoteTopologyCatalog::Entry> m_removeExpectedAfter;
    QString m_topologyResizeId;
    quint64 m_topologyResizeWorkerId = 0;
    quint64 m_topologyResizeBinding = 0;
    QString m_topologyResizeGeneration;
    quint64 m_topologyResizeRevision = 0;
    QString m_topologyResizeOutputId;
    QString m_topologyResizeBackendKey;
    QVector<RemoteTopologyCatalog::Entry> m_topologyResizeExpectedAfter;
    bool m_topologyResizeExpectedChange = false;
    bool m_topologyPrimaryPending = false;
    bool m_topologyMixedPending = false;
    bool m_topologyMixedCreatePending = false;
    bool m_experimentalMultiResize = false;
    bool m_experimentalPrimary = false;
    bool m_experimentalMixed = false;
    QString m_topologyId;
    quint64 m_topologyBinding = 0;
    QString m_resizeId;
    quint64 m_nextResizeId = 0;
    quint64 m_resizeWorkerId = 0;
    quint64 m_resizeGeneration = 0;
    bool m_closing = false;
};
}
