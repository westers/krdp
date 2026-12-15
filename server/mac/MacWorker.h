// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QLocalSocket>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>

#include "CaptureSettle.h"
#include "ConsoleWorkerOutbox.h"
#include "ConsoleWorkerWire.h"
#include "DisplayWakePolicy.h"
#include "FrameSource.h"
#include "InputSink.h"
#include "InputSourceChoice.h"
#include "LoginWindowGate.h"
#include "MacCursorFeed.h"
#include "Permissions.h"
#include "SessionGuard.h"
#include "VtEncoder.h"

namespace KRdp
{
/**
 * The capture worker of a Mac desktop: the broker protocol of ConsoleWorkerWire over a connection that is already
 * established (BrokerLink), one screen from a FrameSource through a VtEncoder, input to an InputSink. Records for
 * features this worker does not have (clipboard, sound, devices, monitor changes) are ignored.
 */
class MacWorker : public QObject
{
    Q_OBJECT
public:
    MacWorker(std::unique_ptr<FrameSource> source, std::unique_ptr<InputSink> input, const ConsoleWorkerWire::EncoderCaps &caps,
              QObject *parent = nullptr);
    ~MacWorker() override;

    /** Replaces the encoder (tests: a double that fails on demand). False, and nothing changes, once start() was called. */
    bool setEncoder(std::unique_ptr<VtEncoder> encoder);

    /** What macOS lets this worker do; checked at start(). Without one the worker assumes it may do everything. Before start(). */
    void setPermissions(std::shared_ptr<Permissions> permissions) { m_permissions = std::move(permissions); }

    /** Consecutive lost pictures that make the worker reopen its encoder, and again before it gives up. */
    static constexpr int MaxLostPictures = 5;

    /** While a session runs, macOS is asked this often whether Accessibility is still allowed (Decision D5, Ruling R21). */
    static constexpr int PermissionRecheckMs = 3000;
    /** Tests only: a shorter recheck interval. Before start(). */
    void setPermissionRecheckInterval(int milliseconds) { m_permissionTimer.setInterval(milliseconds); }

    /**
     * The wake and lock decisions (plan 3). Without one the worker ignores the broker's DisplayPolicy, locks nothing and ends on a
     * fatal capture error, as before. Before start().
     */
    void setSessionGuard(std::shared_ptr<SessionGuard> guard) { m_guard = std::move(guard); }

    /**
     * The Mac's cursor reader. With one, start() reads the cursor once: when that works the capture leaves the pointer out and the worker
     * sends the cursor's shape for the client to draw; when it fails, or fails later for 2 s in a row, the pointer stays (or goes back) in
     * the picture and the client is sent one Hidden shape. Without one: the pointer is in the picture. Before start().
     */
    void setCursorReader(std::unique_ptr<MacCursor::CursorReader> reader) { m_cursorReader = std::move(reader); }

    /** The login window's worker: the Hello carries LoginWindowSeat::sessionId() and uid 0. Before start(). */
    void setLoginWindow(bool loginWindow) { m_loginWindow = loginWindow; }

    /**
     * Login-window worker only: \a stillOnConsole is asked every \a intervalMs (the real one is an uncached read of both console signals).
     * The first no closes the input path at once (the idle input helper must not outlive the login window). The next read decides: yes
     * opens a fresh input path through setInputFactory() and the worker lives; no ends the worker: exit 0 when the gate (setLoginWindowGate) confirms a user owns
     * the console, otherwise exit 1 (workerExitCode) so launchd starts a fresh login-window worker. Before start().
     */
    void setLoginWindowConsoleWatch(std::function<bool()> stillOnConsole, int intervalMs = LoginWindowWatchMs)
    {
        m_consoleCheck = std::move(stillOnConsole);
        m_consoleWatch.setInterval(intervalMs);
    }

    /** Makes a fresh input path after the watch closed one on a read that proved wrong. Without one, input stays off. */
    void setInputFactory(std::function<std::unique_ptr<InputSink>()> factory) { m_inputFactory = std::move(factory); }

    /**
     * Login-window worker only: asked with false right before the worker greets the broker and with true right before each capture start
     * (an uncached console read each time). Anything but Go ends the worker at once with the matching exit code; nothing is sent or captured.
     */
    void setLoginWindowGate(std::function<LoginWindowGate(bool atCapture)> gate) { m_gate = std::move(gate); }

    /**
     * With a value above 0 nothing is encoded or sent until the capture size has been the same for that long; then the source is asked for a
     * picture again (R8-2: the login window reports 960x540 for about 2 s). The login-window worker uses 1500, the user worker 0. Before start().
     */
    void setFirstPictureSettleMs(int milliseconds) { m_firstPictureSettleMs = milliseconds; }

    /** After a DisplayPolicy was seen and nobody watches, a capture that gave up is tried again after this long instead of ending the worker (Ruling R6). */
    static constexpr int IdleRetryMs = 2000;
    /** Tests only: a shorter or longer retry interval. */
    void setIdleRetryInterval(int milliseconds) { m_idleRetry.setInterval(milliseconds); }

    /**
     * With a value above 0, capture does not start until the broker has sent its first record or this long has passed with the socket still open:
     * a broker that refuses a worker closes it at once, and a refused try must not start a capture and an encoder (L5, retried every second).
     * 0 (the default): capture starts at once. Before start().
     */
    void setBrokerGraceMs(int milliseconds) { m_brokerGraceMs = milliseconds; }

    /**
     * Whether start() runs the guard's crash recovery (locks the Mac when the last worker died during a session). The process runs it once,
     * before its first try; a try that the broker refuses must not lock again. Default true. Before start().
     */
    void setRecoverFromCrash(bool recover) { m_recoverFromCrash = recover; }

    /** The broker has sent at least one record. */
    bool brokerSpoke() const { return m_brokerSpoke; }

    /** Why the worker ended (meaningful once finished() was emitted). */
    FinishReason finishReason() const { return m_finishReason; }

    /** Takes over \a socketDescriptor and greets the broker as \a uid's desktop. False when it cannot be used. */
    bool start(qintptr socketDescriptor, quint32 uid);

    /** Ends the worker as the broker's Stop does (exit code 0), releasing every held key and button. For SIGTERM. */
    void requestStop() { finish(0, FinishReason::Requested); }

    /** Where a client point in picture pixels is in the screen's global points, clamped to the screen; none when it is not finite. */
    static std::optional<QPointF> pointFor(const FrameSource::Geometry &geometry, const QPointF &pixels);
    /** A relative movement in picture pixels as points; none when it is not finite. */
    static std::optional<QPointF> deltaFor(const FrameSource::Geometry &geometry, const QPointF &pixels);

Q_SIGNALS:
    /** The worker is done: 0 when the broker asked it to stop. The process exits and launchd starts a new one. */
    void finished(int exitCode);

private:
    void readBroker();
    void handle(const ConsoleWorkerWire::Record &record);
    void applyConfig(const ConsoleWorkerWire::EncoderConfig &config);
    void resetConfig();
    void capture(CVPixelBufferRef image, const FrameSource::Geometry &geometry);
    bool openEncoder(const FrameSource::Geometry &geometry);
    void send(const QByteArray &record);
    void inject(const ConsoleWorkerWire::Input &input);
    void startSource();
    void sourceFailed(const FrameSource::Failure &failure);
    void denyPermissions(const QByteArray &tokens);
    /** Ends the session as a missing permission at connect time does, when Accessibility has been switched off since. */
    void recheckPermissions();
    void applyDisplayPolicy(const ConsoleWorkerWire::DisplayPolicy &policy);
    /** Asks the source for a picture on the next turn of the event loop (never from inside capture()). */
    void requestPicture();
    void finish(int exitCode, FinishReason reason);
    void watchConsole();
    /** False (and the worker is ending) when the gate says anything but Go. */
    bool gateAllows(bool atCapture);
    void pictureLost(const char *what);
    /** Decides the cursor mode (one test read) and sends the first cursor record. */
    void startCursor();
    void cursorTick();

    std::unique_ptr<FrameSource> m_source;
    std::unique_ptr<InputSink> m_input;
    ConsoleWorkerWire::EncoderCaps m_caps;
    QLocalSocket m_socket;
    ConsoleWorkerWire::Deframer m_deframer;
    ConsoleWorkerOutbox m_outbox;
    QTimer m_heartbeat;
    QTimer m_permissionTimer;
    std::unique_ptr<MacCursor::CursorReader> m_cursorReader;
    std::unique_ptr<MacCursor::CursorFeed> m_cursorFeed;
    QTimer m_cursorTimer;
    QElapsedTimer m_clock;
    std::unique_ptr<VtEncoder> m_encoder;
    quint64 m_encoderEpoch = 0; // frames of a closed encoder are dropped
    FrameSource::Geometry m_geometry;
    std::optional<ConsoleWorkerWire::Outputs> m_pendingOutputs;
    ConsoleWorkerWire::ControlState m_control;
    VideoCodec m_codec = VideoCodec::Avc420;
    int m_frameRate = 60;
    quint8 m_quality = 80;
    int m_lostPictures = 0; // in a row, since the last good picture
    bool m_reopened = false; // the encoder was reopened since the last good picture
    bool m_lostFrameLogged = false; // one log line per worker, a keyframe request each time
    std::shared_ptr<Permissions> m_permissions;
    bool m_probeRunning = false; // one Accessibility probe at a time
    std::shared_ptr<SessionGuard> m_guard;
    DisplayWakePolicy m_displayPolicy; // the newest accepted policy of this broker connection
    bool m_policySeen = false; // a policy arrived: the broker is paired and tells us who watches
    QTimer m_idleRetry; // single shot: capture gave up while nobody watches, try again quietly
    bool m_idleWaiting = false; // a Fatal was absorbed and no capture has started since
    bool m_startedIdle = false; // the capture start in progress began while nobody watched (an idle retry)
    bool m_viewerRetryUsed = false; // the one immediate retry for a viewer who arrived during an idle start is spent
    bool m_idleLogged = false; // the one log line of this idle period was written
    QTimer m_consoleWatch; // login window only
    std::function<bool()> m_consoleCheck;
    std::function<std::unique_ptr<InputSink>()> m_inputFactory;
    std::function<LoginWindowGate(bool)> m_gate;
    bool m_loginWindow = false;
    bool m_inputClosed = false;
    bool m_consoleDoubt = false; // a read said the login window left; the next one decides
    int m_firstPictureSettleMs = 0;
    bool m_pictureSettled = false;
    std::optional<FrameSource::Geometry> m_settleGeometry;
    QElapsedTimer m_settleClock; // since the settle geometry last changed
    QTimer m_settleTimer;
    bool m_started = false;
    bool m_brokerSpoke = false;
    bool m_recoverFromCrash = true;
    int m_brokerGraceMs = 0;
    QTimer m_graceTimer; // single shot: capture starts when it fires, or at the broker's first record
    FinishReason m_finishReason = FinishReason::Requested;
    bool m_pointerRefusalLogged = false;
    bool m_finished = false;
};
}
