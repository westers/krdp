// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacWorker.h"

#include <QDebug>
#include <QPointer>

#include <cmath>
#include <utility>

#include <unistd.h>

#include "LoginWindowSeat.h"
#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"

namespace KRdp
{
namespace
{
/** The broker's queue limit for video: past this the newest frame is dropped and a keyframe follows. */
constexpr qint64 MaxVideoBacklogBytes = 8 * 1024 * 1024;
}

MacWorker::MacWorker(std::unique_ptr<FrameSource> source, std::unique_ptr<InputSink> input, const ConsoleWorkerWire::EncoderCaps &caps, QObject *parent)
    : QObject(parent)
    , m_source(std::move(source))
    , m_input(std::move(input))
    , m_caps(caps)
    , m_outbox([this](const QByteArray &record) { send(record); })
    , m_encoder(std::make_unique<VtEncoder>())
{
    m_heartbeat.setInterval(ConsoleWorkerWire::HeartbeatIntervalMs);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] { m_outbox.heartbeat(); });
    m_permissionTimer.setInterval(PermissionRecheckMs);
    connect(&m_permissionTimer, &QTimer::timeout, this, [this] { recheckPermissions(); });
    m_cursorTimer.setInterval(int(MacCursor::CursorFeed::PollMs));
    connect(&m_cursorTimer, &QTimer::timeout, this, [this] { cursorTick(); });
    m_consoleWatch.setInterval(500);
    connect(&m_consoleWatch, &QTimer::timeout, this, [this] { watchConsole(); });
    m_idleRetry.setSingleShot(true);
    m_idleRetry.setInterval(IdleRetryMs);
    m_settleTimer.setSingleShot(true);
    connect(&m_settleTimer, &QTimer::timeout, this, [this] {
        if (m_finished) return;
        m_pictureSettled = true;
        qInfo() << "Screen capture: the size held for" << m_firstPictureSettleMs << "ms; sending pictures";
        requestPicture(); // the screen may be still: ask the source for a picture now
    });
    connect(&m_idleRetry, &QTimer::timeout, this, [this] {
        if (m_finished || !m_idleWaiting) return;
        m_idleWaiting = false;
        startSource();
    });
    connect(&m_socket, &QLocalSocket::readyRead, this, &MacWorker::readBroker);
    m_graceTimer.setSingleShot(true);
    connect(&m_graceTimer, &QTimer::timeout, this, [this] {
        if (!m_finished) startSource();
    });
    connect(&m_socket, &QLocalSocket::disconnected, this, [this] {
        // A broker that closes before it said anything did not expect this worker (L5); one that spoke and then went is a lost broker.
        finish(1, m_brokerSpoke ? FinishReason::BrokerLost : FinishReason::BrokerRefused);
    });
}

MacWorker::~MacWorker()
{
    m_source->stop();
    m_encoder->close();
    m_socket.disconnect(this);
}

bool MacWorker::setEncoder(std::unique_ptr<VtEncoder> encoder)
{
    if (m_started || !encoder) return false;
    m_encoder = std::move(encoder);
    return true;
}

bool MacWorker::start(qintptr socketDescriptor, quint32 uid)
{
    if (m_started) return false;
    m_started = true;
    if (!m_socket.setSocketDescriptor(socketDescriptor)) {
        ::close(int(socketDescriptor));
        return false;
    }
    if (!gateAllows(false)) return true; // a user owns the console: no greeting at all
    if (m_guard && m_recoverFromCrash) m_guard->recoverFromCrash(); // the last worker died during a session: lock the Mac now, whatever the permissions say
    m_clock.start();
    const QString sessionId = m_loginWindow ? LoginWindowSeat::sessionId() : MacConsoleSeat::sessionId(uid);
    m_outbox.hello({sessionId, uid, MacWorkerGate::helloToken()});
    if (m_loginWindow && m_consoleCheck) m_consoleWatch.start();
    m_outbox.caps(m_caps);
    m_heartbeat.start();
    if (m_permissions) {
        const PermissionState state = m_permissions->check();
        if (!state.all()) {
            qWarning().noquote() << "macOS has not allowed this worker:" << state.missingNames().join(QStringLiteral(", "));
            denyPermissions(state.missingTokens());
            return true; // the connection is still ours to close
        }
    }
    startCursor();
    if (m_permissions) m_permissionTimer.start(); // a permission switched off later ends the session (Task 16b)
    if (m_brokerGraceMs > 0 && !m_brokerSpoke) {
        m_graceTimer.start(m_brokerGraceMs); // L5: a refused try must not start a capture
        return true;
    }
    startSource();
    return true;
}

void MacWorker::startCursor()
{
    if (m_cursorReader) {
        m_cursorFeed = std::make_unique<MacCursor::CursorFeed>(*m_cursorReader);
        const auto start = m_cursorFeed->start();
        qInfo().noquote() << start.logLine;
        if (start.clientDrawn) {
            m_source->setShowsCursor(false); // before the capture opens: the client draws the pointer
            m_cursorTimer.start();
            cursorTick();
            return;
        }
    }
    // The Mac's own pointer is part of the picture (the capture draws it): the client shows none of its own.
    ConsoleWorkerWire::CursorShape hidden;
    hidden.type = ConsoleWorkerWire::CursorShape::Type::Hidden;
    m_outbox.cursor(hidden);
}

void MacWorker::cursorTick()
{
    if (m_finished || !m_cursorFeed) return;
    if (const auto shape = m_cursorFeed->poll(m_clock.elapsed())) m_outbox.cursor(*shape);
    if (m_cursorFeed->takeGiveUp()) {
        qWarning().noquote() << m_cursorFeed->giveUpLine();
        m_cursorTimer.stop();
        ConsoleWorkerWire::CursorShape hidden;
        hidden.type = ConsoleWorkerWire::CursorShape::Type::Hidden;
        m_outbox.cursor(hidden);
        m_source->setShowsCursor(true);
        m_source->resend(); // the kept picture has no pointer in it
    }
}

bool MacWorker::gateAllows(bool atCapture)
{
    if (!m_gate) return true;
    switch (m_gate(atCapture)) {
    case LoginWindowGate::Go:
        return true;
    case LoginWindowGate::UserOwnsConsole:
        qInfo() << "A user owns the console; the login-window worker does not greet or capture and ends";
        finish(LoginWindowExit::UserOwnsConsole, FinishReason::ConsoleGate);
        return false;
    case LoginWindowGate::Wait:
        qInfo() << "The login window is not confirmed on the console; the login-window worker does not greet or capture and waits";
        finish(1, FinishReason::ConsoleUnconfirmed); // retried inside the process (retryAfterFinish); never an exit that launchd would not undo
    case LoginWindowGate::NoDisplays:
        qInfo() << "This process sees no display yet; the login-window worker does not capture and waits for one";
        finish(0, FinishReason::NoDisplays); // retried inside the process (retryAfterFinish), never an exit for launchd
        return false;
    }
    return false;
}

void MacWorker::startSource()
{
    if (!gateAllows(true)) return;
    m_startedIdle = m_guard && m_policySeen && !m_displayPolicy.current().active;
    m_source->start(
        m_frameRate,
        [this](CVPixelBufferRef image, const FrameSource::Geometry &geometry) { capture(image, geometry); },
        [this](const FrameSource::Failure &failure) { sourceFailed(failure); });
}

void MacWorker::sourceFailed(const FrameSource::Failure &failure)
{
    if (m_finished) return;
    const bool idle = m_guard && m_policySeen && !m_displayPolicy.current().active;
    if (failure.kind == FrameSource::Failure::Kind::Fatal && m_guard && m_policySeen && !idle && m_startedIdle && !m_viewerRetryUsed) {
        // A viewer arrived while an idle retry was starting, and that start gave up while the display is still waking. Look for the
        // screen again at once, once, through the normal supervisor path (Ruling R6); a second failure ends the worker as before.
        m_viewerRetryUsed = true;
        qInfo() << "Screen capture: a viewer arrived during an idle start that failed; trying again at once";
        startSource();
        return;
    }
    if (failure.kind == FrameSource::Failure::Kind::Fatal && idle) {
        // Nobody watches and the screen cannot be captured now (a sleeping display). Ending would make launchd restart us every
        // second (2b-i, G8 and G10): wait quietly, and capture again when a viewer arrives or the timer fires (Ruling R6).
        if (!std::exchange(m_idleLogged, true)) qInfo() << "Screen capture: unavailable while nobody is connected; waiting for a viewer or the screen";
        m_idleWaiting = true;
        m_idleRetry.start();
        return;
    }
    qWarning().noquote() << "Screen capture:" << failure.reason;
    if (failure.kind == FrameSource::Failure::Kind::PermissionDenied) {
        denyPermissions(PermissionState{false, true}.missingTokens());
    } else if (failure.kind == FrameSource::Failure::Kind::Fatal) {
        finish(1, FinishReason::CaptureFatal);
    }
}

/** Tells the broker which permission is missing (it refuses the client with that reason), then ends: launchd restarts us. */
void MacWorker::denyPermissions(const QByteArray &tokens)
{
    send(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error, QByteArray(ConsoleWorkerWire::PermissionMissingError.data()) + ": " + tokens));
    finish(1, FinishReason::PermissionMissing);
}

void MacWorker::recheckPermissions()
{
    if (m_finished || !m_permissions || m_probeRunning) return;
    m_probeRunning = true;
    m_permissions->probeAccessibility([this, alive = QPointer<MacWorker>(this)](std::optional<bool> trusted) {
        if (!alive) return;
        m_probeRunning = false;
        if (m_finished || !trusted || *trusted) return; // a probe that could not tell changes nothing
        // Events posted without Accessibility are discarded silently: the person at the client would type into nothing. End the
        // session on the path of a permission that was missing at connect time (2b-i); no new record, no new wording.
        qWarning().noquote() << "macOS no longer allows this worker:" << permissionName(PermissionKind::Accessibility);
        denyPermissions(PermissionState{true, false}.missingTokens());
    });
}

void MacWorker::requestPicture()
{
    QMetaObject::invokeMethod(
        this,
        [this] {
            if (!m_finished) m_source->resend();
        },
        Qt::QueuedConnection);
}

void MacWorker::send(const QByteArray &record)
{
    if (m_socket.state() == QLocalSocket::ConnectedState) {
        m_socket.write(record);
    }
}

bool MacWorker::openEncoder(const FrameSource::Geometry &geometry)
{
    const quint64 epoch = ++m_encoderEpoch;
    const VideoCodec codec = m_codec;
    const QSize size = geometry.pixels;
    QString error;
    const bool opened = m_encoder->open(
        {size, m_frameRate, m_quality, codec},
        [this, epoch, codec, size](const QByteArray &data, bool keyFrame) {
            QMetaObject::invokeMethod(
                this,
                [this, epoch, codec, size, data, keyFrame] {
                    if (epoch != m_encoderEpoch || m_finished) return;
                    if (m_loginWindow && m_consoleDoubt) return; // the login window may have left the console: no picture goes out
                    if (data.isEmpty()) {
                        pictureLost("lost a picture");
                        return;
                    }
                    m_lostPictures = 0;
                    m_reopened = false;
                    m_outbox.ready(); // the first encoded picture confirms capture
                    // The broker drops a worker that describes its screens before Ready.
                    if (m_pendingOutputs) {
                        send(ConsoleWorkerWire::frame(*std::exchange(m_pendingOutputs, std::nullopt)));
                    }
                    VideoFrame frame;
                    frame.size = size;
                    frame.data = data;
                    frame.isKeyFrame = keyFrame;
                    frame.codec = codec;
                    // RDPGFX monitor rectangles describe encoded pixels, not the screen's points.
                    frame.monitors = {{QRect(QPoint(0, 0), size), true}};
                    send(ConsoleWorkerWire::frame(frame));
                },
                Qt::QueuedConnection);
        },
        &error);
    if (!opened) {
        send(ConsoleWorkerWire::frame(ConsoleWorkerWire::Kind::Error,
                                      QByteArray(ConsoleWorkerWire::EncoderFailedError.data()) + ": " + error.toUtf8()));
        return false;
    }
    m_outbox.report({ConsoleWorkerWire::EncoderReport::Event::Backend, codec, true});
    return true;
}

void MacWorker::capture(CVPixelBufferRef image, const FrameSource::Geometry &geometry)
{
    if (m_finished) return;
    if (m_firstPictureSettleMs > 0 && !m_pictureSettled) {
        const qint64 held = m_settleClock.isValid() ? m_settleClock.elapsed() : 0;
        switch (settleDecision(m_settleGeometry, geometry, held, m_firstPictureSettleMs)) {
        case SettleDecision::Restart:
            m_settleGeometry = geometry;
            m_settleClock.restart();
            m_settleTimer.start(m_firstPictureSettleMs);
            return; // nothing is encoded or sent while the size may still change
        case SettleDecision::Wait:
            return;
        case SettleDecision::Send:
            m_pictureSettled = true;
            m_settleTimer.stop();
            break;
        }
    }
    // Nothing may reach a user's desktop: from the first bad console read a client at the login window gets no picture, as it gets no input.
    if (m_loginWindow && m_consoleDoubt) return;
    m_idleLogged = false;
    m_idleWaiting = false;
    m_viewerRetryUsed = false;
    m_idleRetry.stop();
    const bool changed = geometry != m_geometry;
    if (changed) {
        m_geometry = geometry;
        ConsoleWorkerWire::Outputs outputs;
        outputs.monitors.append({geometry.name, QRect(QPoint(0, 0), geometry.points.size()),
                                 geometry.points.width() ? double(geometry.pixels.width()) / geometry.points.width() : 1.0, true});
        outputs.compositorOrigin = geometry.points.topLeft();
        m_pendingOutputs = outputs; // sent with the next picture
    }
    if (!m_encoder->isOpen() || m_encoder->config().size != geometry.pixels || m_encoder->config().codec != m_codec) {
        if (!openEncoder(geometry)) {
            finish(1, FinishReason::EncoderFailed);
            return;
        }
    }
    if (m_socket.bytesToWrite() > MaxVideoBacklogBytes) {
        m_encoder->requestKeyFrame();
        return;
    }
    if (!m_encoder->encode(image, m_clock.nsecsElapsed() / 1000)) {
        pictureLost("refused a picture");
    }
}

/**
 * A picture was lost (the encoder refused it, or reported it lost). Later pictures reference it, so the client needs
 * a keyframe. MaxLostPictures in a row with no good picture between (about 80 ms of a 60 Hz screen, and never longer
 * than the same number of pictures) means the encoder is gone: reopen it once; if the same number are lost again, or it
 * will not open, give up so launchd restarts the worker. A good picture resets both counts.
 */
void MacWorker::pictureLost(const char *what)
{
    if (m_finished) return;
    if (!m_lostFrameLogged) qWarning() << "The video encoder" << what << "; asking for a keyframe";
    m_lostFrameLogged = true;
    m_encoder->requestKeyFrame();
    if (++m_lostPictures < MaxLostPictures) return;
    m_lostPictures = 0;
    if (m_reopened) {
        qWarning() << "The video encoder keeps failing after a reopen; ending the worker";
        finish(1, FinishReason::EncoderFailed);
        return;
    }
    m_reopened = true;
    qWarning() << "The video encoder keeps failing; reopening it";
    m_encoder->close();
    if (!openEncoder(m_geometry)) {
        finish(1, FinishReason::EncoderFailed);
        return;
    }
    requestPicture(); // a screen that has not changed sends nothing for the new encoder to start from
}

void MacWorker::readBroker()
{
    if (m_finished) return;
    // The first record proves that the broker accepted this worker. Capture waits for it (or for the grace period, see start()), so a try that
    // the broker refuses closes the socket before any capture or encoder exists. startSource() runs before the record is handled: that is
    // what start() would have done at once, and no policy has been seen yet in either case.
    if (m_socket.bytesAvailable() > 0 && !std::exchange(m_brokerSpoke, true) && m_graceTimer.isActive()) {
        m_graceTimer.stop();
        startSource();
    }
    m_deframer.feed(m_socket.readAll());
    while (const auto record = m_deframer.next()) {
        handle(*record);
        if (m_finished) return;
    }
    if (m_deframer.overflowed() || m_deframer.takeInvalidCount() != 0) {
        qWarning() << "Invalid record from the broker (is it the paired version?)";
        finish(1, FinishReason::InvalidRecord);
    }
}

void MacWorker::handle(const ConsoleWorkerWire::Record &record)
{
    using ConsoleWorkerWire::Kind;
    if (m_finished) return; // a record read while the worker is ending changes nothing (no wake, hold or marker)
    if (record.kind == Kind::Stop) {
        finish(0, FinishReason::BrokerStopped);
    } else if (record.kind == Kind::DisplayPolicy) {
        const auto policy = ConsoleWorkerWire::displayPolicy(record);
        if (!policy) {
            qWarning() << "Malformed display policy from the broker (is it the paired version?)";
            finish(1, FinishReason::InvalidRecord);
            return;
        }
        applyDisplayPolicy(*policy);
    } else if (record.kind == Kind::RequestKeyFrame) {
        m_encoder->requestKeyFrame();
        requestPicture();
    } else if (const auto state = ConsoleWorkerWire::controlState(record)) {
        if (*state != m_control) {
            m_control = *state;
            m_input->releaseAll();
            resetConfig();
        }
    } else if (const auto config = ConsoleWorkerWire::encoderConfig(record)) {
        if (m_control.active && config->generation == m_control.generation) applyConfig(*config);
    } else if (const auto quality = ConsoleWorkerWire::videoQuality(record)) {
        if (m_control.active && quality->generation == m_control.generation) {
            m_quality = quality->quality;
            m_encoder->setQuality(m_quality);
        }
    } else if (const auto input = ConsoleWorkerWire::input(record)) {
        if (m_control.active) inject(*input);
    }
    // Everything else is a feature this worker does not have: ignored, never an error.
}

std::optional<QPointF> MacWorker::pointFor(const FrameSource::Geometry &geometry, const QPointF &pixels)
{
    // The client points at pixels of the picture; input is posted in the screen's global points.
    if (geometry.pixels.isEmpty() || geometry.points.isEmpty() || !std::isfinite(pixels.x()) || !std::isfinite(pixels.y())) {
        return std::nullopt;
    }
    // Inside the picture, so inside the screen: a point on the far edge would belong to the display next to it.
    const double x = qBound(0.0, pixels.x(), double(geometry.pixels.width() - 1));
    const double y = qBound(0.0, pixels.y(), double(geometry.pixels.height() - 1));
    return QPointF(geometry.points.x() + x * geometry.points.width() / geometry.pixels.width(),
                   geometry.points.y() + y * geometry.points.height() / geometry.pixels.height());
}

std::optional<QPointF> MacWorker::deltaFor(const FrameSource::Geometry &geometry, const QPointF &pixels)
{
    if (!std::isfinite(pixels.x()) || !std::isfinite(pixels.y())) return std::nullopt;
    // An empty geometry (no screen yet) deliberately passes the delta through unscaled.
    if (geometry.pixels.isEmpty() || geometry.points.isEmpty()) return pixels;
    return QPointF(pixels.x() * geometry.points.width() / geometry.pixels.width(), pixels.y() * geometry.points.height() / geometry.pixels.height());
}

void MacWorker::inject(const ConsoleWorkerWire::Input &input)
{
    using Type = ConsoleWorkerWire::Input::Type;
    std::optional<QPointF> where = QPointF(); // a key has no position and needs no screen
    if (input.type == Type::Mouse || input.type == Type::Wheel) where = pointFor(m_geometry, input.position);
    else if (input.type == Type::RelativePointer) where = deltaFor(m_geometry, input.position);
    if (!where) {
        if (!std::exchange(m_pointerRefusalLogged, true)) qWarning() << "Pointer input dropped: no screen yet, or a position that is not a number";
        return;
    }
    // Only pointer moves count (a press, a wheel turn or a key does not): macOS keeps a typing-hidden cursor hidden otherwise.
    if (m_cursorFeed && (input.type == Type::RelativePointer || (input.type == Type::Mouse && input.eventType == QEvent::MouseMove)))
        m_cursorFeed->notePointerMove(m_clock.elapsed());
    m_input->inject(input, *where);
}

void MacWorker::applyConfig(const ConsoleWorkerWire::EncoderConfig &config)
{
    const VideoCodec codec = config.codec == VideoCodec::Hevc ? VideoCodec::Hevc : VideoCodec::Avc420;
    int frameRate = qBound(1, int(config.frameRate), 60);
    if (config.settings && config.settings->maxFrameRate > 0) frameRate = qMin(frameRate, config.settings->maxFrameRate);
    if (codec != m_codec) {
        m_codec = codec; // the next picture reopens the encoder, starting with a keyframe
        requestPicture(); // ... and a screen that does not change has to supply that picture
    }
    if (frameRate != m_frameRate) {
        m_frameRate = frameRate;
        m_encoder->setFrameRate(frameRate);
        startSource();
    }
}

void MacWorker::resetConfig()
{
    m_quality = 80;
    m_encoder->setQuality(m_quality);
    applyConfig({});
}

void MacWorker::applyDisplayPolicy(const ConsoleWorkerWire::DisplayPolicy &policy)
{
    if (!m_displayPolicy.accept(policy)) return; // stale, repeated or contradictory: changes nothing
    m_policySeen = true;
    if (!policy.active) m_viewerRetryUsed = false;
    qInfo() << "Display policy: viewer" << (policy.active ? "on" : "off") << "wake" << (policy.wakeEnabled ? "on" : "off") << "connected" << (policy.connected ? "on" : "off") << "revision"
            << policy.revision;
    if (m_guard) m_guard->setViewerPolicy(policy.active, policy.wakeEnabled, policy.connected);
    if (policy.active && m_idleWaiting) {
        m_idleWaiting = false; // a viewer is waiting: capture again now, the display was just woken
        m_idleRetry.stop();
        startSource();
    }
}

/**
 * Login window only; nothing may reach a user's desktop. The first read that says "not the login window" stops input at once; the next read decides: still
 * not, the worker ends (exit 0, as at the live sign-in); back again, a fresh input path opens (one unreadable read must not kill a healthy session).
 */
void MacWorker::watchConsole()
{
    if (m_finished || !m_consoleCheck) return;
    const bool onConsole = m_consoleCheck();
    if (onConsole) {
        if (!m_consoleDoubt) return;
        m_consoleDoubt = false;
        qInfo() << "The login window is on the console again; input resumes";
        if (m_inputFactory) {
            m_input = m_inputFactory();
            m_inputClosed = false;
        }
        m_encoder->requestKeyFrame(); // pictures dropped while in doubt left a gap the client must not decode across
        requestPicture();
        return;
    }
    if (!m_consoleDoubt) {
        m_consoleDoubt = true;
        if (!std::exchange(m_inputClosed, true)) m_input->close();
        qInfo() << "The login window is not confirmed on the console; input has stopped";
        return;
    }
    // Two bad reads. A user is confirmed (both signals say so): this launch has nothing left to do, exit 0. Anything else (unreadable twice, signals that
    // disagree) stops input and frames and exits 1, so launchd starts a worker again: the remote owner must not be left without a login-window worker.
    if (m_gate && m_gate(false) == LoginWindowGate::UserOwnsConsole) {
        qInfo() << "A user owns the console; the login-window worker ends";
        finish(LoginWindowExit::UserOwnsConsole, FinishReason::ConsoleGate);
        return;
    }
    qInfo() << "The login window is no longer on the console and no user is confirmed; the login-window worker ends and is started again";
    finish(1, FinishReason::ConsoleUnreadable);
}

void MacWorker::finish(int exitCode, FinishReason reason)
{
    if (m_finished) return;
    if (const auto code = workerExitCode(m_loginWindow ? SeatMode::LoginWindow : SeatMode::User, reason)) exitCode = *code; // the table decides, not the call site
    m_finished = true;
    m_finishReason = reason;
    m_graceTimer.stop();
    m_consoleWatch.stop();
    m_heartbeat.stop();
    m_permissionTimer.stop();
    m_cursorTimer.stop();
    m_idleRetry.stop();
    m_settleTimer.stop();
    m_source->stop();
    m_encoder->close();
    m_input->releaseAll();
    if (!std::exchange(m_inputClosed, true)) m_input->close(); // no input helper outlives the worker
    m_socket.disconnectFromServer();
    if (!m_guard) {
        Q_EMIT finished(exitCode);
        return;
    }
    // Every way a session ends leaves the Mac locked (Rulings R3 and R7): the guard locks first, then the worker reports that it is done.
    m_guard->ending([self = QPointer<MacWorker>(this), exitCode] {
        if (self) Q_EMIT self->finished(exitCode);
    });
}
}
