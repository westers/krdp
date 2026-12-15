// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// farside-worker: started by launchd in the console user's session, connects to the broker and retries until
// one is there that expects it.
#include <QCommandLineParser>
#include <QCoreApplication>
#include "QtPluginPin.h"
#include <QDir>
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTextStream>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <cstring>
#include <memory>

#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <CoreFoundation/CoreFoundation.h>
#include <SystemConfiguration/SystemConfiguration.h>

#include "BrokerLink.h"
#include "CGEventPoster.h"
#include "EncoderSupport.h"
#include "InputSourceChoice.h"
#include "LoginWindowInput.h"
#include "MacInputEnvironment.h"
#include "MacWorker.h"
#include "Permissions.h"
#include "PlannedInputSink.h"
#include "FileSessionMarker.h"
#include "MacSystem.h"
#include "NullSessionMarker.h"
#include "SessionGuard.h"
#include "MacCursorSource.h"
#include "ScreenCaptureKitSource.h"
#include "TestPatternSource.h"

namespace
{
/** The test-pattern worker never posts input: it only counts it (Ruling R2 of plan 2b-ii). */
class LoggingInput final : public KRdp::InputSink
{
public:
    void inject(const KRdp::ConsoleWorkerWire::Input &input, const QPointF &) override
    {
        // Never the key or the text: a password is typed through here.
        if (++m_events % 100 == 1) qInfo() << "Input received; last type" << int(input.type) << "total" << m_events;
    }
    void releaseAll() override {}

private:
    quint64 m_events = 0;
};

void printPermissions(const KRdp::PermissionState &state)
{
    QTextStream out(stdout);
    out << KRdp::permissionName(KRdp::PermissionKind::ScreenRecording) << ": " << (state.screenRecording ? "allowed" : "missing") << Qt::endl;
    out << KRdp::permissionName(KRdp::PermissionKind::Accessibility) << ": " << (state.accessibility ? "allowed" : "missing") << Qt::endl;
}

/** The grant run: asks for ONE permission (Screen Recording first), because macOS applies Screen Recording to a process started afterwards. */
int grantRun()
{
    QTextStream out(stdout);
    auto permissions = KRdp::Permissions::system();
    const KRdp::PermissionState before = permissions->check();
    printPermissions(before);
    const auto next = before.firstMissing();
    if (!next) {
        out << "grant: all allowed" << Qt::endl;
        return 0;
    }
    permissions->request(*next);
    out << "grant: asked for " << KRdp::permissionName(*next) << "; switch Farside Worker on in System Settings, then run grant again" << Qt::endl;
    // The prompt belongs to this process: keep it alive while the person answers (Accessibility can turn allowed in that time).
    for (int second = 0; second < 20 && !permissions->check().all(); ++second) ::sleep(1);
    const KRdp::PermissionState state = permissions->check();
    printPermissions(state);
    return state.all() ? 0 : 2;
}
}

int main(int argc, char **argv)
{
    // The Accessibility probe child (a fresh process reads the live grant): before anything else, no application, no display.
    if (KRdp::wantsAccessibilityProbe(argc, argv)) return KRdp::runAccessibilityProbe();
    // The login-window input helper is a child of this binary: it does nothing else and touches no window-server API.
    if (KRdp::wantsLoginWindowInputHelper(argc, argv)) return KRdp::runLoginWindowInputHelper(argc, argv);
    // A root worker (the login window's) must not run JIT-compiled regular expressions: set before Qt reads it.
    if (::geteuid() == 0) qputenv("QT_ENABLE_REGEXP_JIT", "0");
    // The worker's memory holds the screen: no core files.
    ::signal(SIGPIPE, SIG_IGN); // a vanished broker is a write error, not a signal death
    const rlimit noCore{0, 0};
    if (::setrlimit(RLIMIT_CORE, &noCore) != 0) qWarning("cannot disable core files: %s", std::strerror(errno));
    // A timestamp on every line: the live gate reads its timings (idle period, lock delay, flaps) from worker.log. Mac worker only.
    qSetMessagePattern(QStringLiteral("%{time yyyy-MM-ddTHH:mm:ss.zzz} %{type} %{message}"));
    KRdp::dropQtPluginEnvironment();
    QCoreApplication application(argc, argv);
    KRdp::pinQtLibraryPaths(QStringLiteral("../PlugIns")); // inside farside-worker.app, never Homebrew or QT_PLUGIN_PATH
    if (KRdp::printLibraryPathsIfAsked(argc, argv)) return 0;
    application.setApplicationName(QStringLiteral("farside-worker"));
    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption directoryOption(QStringLiteral("runtime-directory"), QStringLiteral("The broker's socket directory."),
                                             QStringLiteral("path"), QStringLiteral("/private/var/run/farside"));
    parser.addOption(directoryOption);
    const QCommandLineOption sourceOption(QStringLiteral("source"), QStringLiteral("Where the pictures come from: capture or testpattern."),
                                          QStringLiteral("name"), QStringLiteral("capture"));
    parser.addOption(sourceOption);
    const QCommandLineOption lockOption(QStringLiteral("lock-on-disconnect"),
                                        QStringLiteral("Lock this Mac when the last client has gone: on or off."), QStringLiteral("on|off"),
                                        QStringLiteral("on"));
    parser.addOption(lockOption);
    const QCommandLineOption grantOption(QStringLiteral("request-permissions"),
                                         QStringLiteral("Ask macOS for the first missing permission, print the state and exit."));
    parser.addOption(grantOption);
    const QCommandLineOption seatOption(QStringLiteral("seat"), QStringLiteral("Which console this worker serves: user or login-window."),
                                        QStringLiteral("name"), QStringLiteral("user"));
    parser.addOption(seatOption);
    parser.process(application);

    if (parser.isSet(grantOption)) return grantRun(); // before the encoder probe and before any worker exists

    const QString sourceName = parser.value(sourceOption);
    if (sourceName != QLatin1String("testpattern") && sourceName != QLatin1String("capture")) {
        qCritical().noquote() << "Unknown --source" << sourceName << "(capture or testpattern)";
        return 2;
    }
    const QString lockValue = parser.value(lockOption);
    const std::optional<bool> lockOnDisconnect = KRdp::parseLockOnDisconnect(lockValue);
    if (!lockOnDisconnect) {
        qCritical().noquote() << "Unknown --lock-on-disconnect" << lockValue << "(on or off)";
        return 2;
    }
    const auto seat = KRdp::parseSeat(parser.value(seatOption));
    if (!seat) {
        qCritical().noquote() << "Unknown --seat" << parser.value(seatOption) << "(user or login-window)";
        return 2;
    }
    const bool loginWindow = *seat == KRdp::SeatMode::LoginWindow;
    if (loginWindow && ::geteuid() != 0) {
        qCritical("--seat login-window needs a root worker (the LoginWindow LaunchAgent)");
        return 2;
    }
    const bool useCapture = sourceName == QLatin1String("capture");
    const bool realInput = KRdp::usesRealInput(sourceName); // only capture ever posts input

    std::unique_ptr<KRdp::MacWorker> worker;
    QTimer retry;
    retry.setInterval(1000);
    QString lastError;
    const auto makeSource = [useCapture]() -> std::unique_ptr<KRdp::FrameSource> {
        if (useCapture) return std::make_unique<KRdp::ScreenCaptureKitSource>();
        return std::make_unique<KRdp::TestPatternSource>();
    };
    // Real input only with real capture: a test-pattern worker (the tests, old scripts) never moves this Mac's pointer.
    const auto makeInput = [realInput, loginWindow]() -> std::unique_ptr<KRdp::InputSink> {
        if (!realInput) return std::make_unique<LoggingInput>();
        if (loginWindow) {
            qInfo() << "Input: events are posted to the login window through IOHIDPostEvent from a helper";
            return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeLoginWindowIohidPoster(), KRdp::makeMacInputEnvironment(true));
        }
        qInfo() << "Input: events are posted to this Mac through CGEvent";
        return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeCGEventPoster(), KRdp::makeMacInputEnvironment());
    };
    // The login window's worker makes no window-server call until the LOGIN WINDOW is on the console (two signals, read uncached on every
    // attempt), and then waits a little more (R3a). A user on the console ends it cleanly: it never captures a user's desktop.
    bool waitingLogged = false;
    bool noDisplayLogged = false;
    // L5: the broker closed on a worker before it said anything (it did not expect one yet): stay alive and try again, 1 s, 2 s, then 5 s,
    // instead of waiting out launchd's 10 s throttle. Capture does not start for such a try (MacWorker::setBrokerGraceMs).
    constexpr int BrokerGraceMs = 250;
    bool refusalLogged = false;
    KRdp::RefusalBackoff backoff; // the wait after a refusal; the poll timer `retry` stays at one second
    QElapsedTimer clock;
    clock.start();
    bool recoverFromCrash = true; // once per process, before the first try
    // L3: another user owns the console: no worker is created at all, so nothing can wake, hold awake or lock that user's screen.
    KRdp::OtherUserQuiet otherUser;
    QElapsedTimer settle;
    constexpr qint64 LoginWindowSettleMs = 3000;
    const auto attempt = [&] {
        uid_t consoleUid = 0;
        gid_t consoleGid = 0;
        QString consoleName;
        if (!loginWindow) {
            if (CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &consoleUid, &consoleGid)) {
                consoleName = QString::fromCFString(name);
                CFRelease(name);
            }
        }
        if (loginWindow) {
            const KRdp::LoginWindowGate gate = KRdp::readLoginWindowGate(false); // the console only: no display call before the login window is confirmed (R3a)
            backoff.observe(int(gate), 0);
            if (gate == KRdp::LoginWindowGate::UserOwnsConsole) {
                qInfo() << "A user owns the console; the login-window worker ends without greeting";
                retry.stop();
                QCoreApplication::exit(KRdp::LoginWindowExit::UserOwnsConsole);
                return;
            }
            if (gate != KRdp::LoginWindowGate::Go) {
                settle.invalidate(); // the settle time counts from the last time the login window was NOT confirmed
                if (!std::exchange(waitingLogged, true)) qInfo() << "Waiting for the login window to be on the console";
                return;
            }
            if (!settle.isValid()) settle.start();
            if (settle.elapsed() < LoginWindowSettleMs) return; // no window-server call right as the login window appears (R3a)
            // Only now (console confirmed and settled) are the displays counted: none means wait for one, not exit.
            if (KRdp::readLoginWindowGate(true) == KRdp::LoginWindowGate::NoDisplays) {
                if (!std::exchange(noDisplayLogged, true)) qInfo() << "No display yet; the login-window worker waits for one";
                return;
            }
            if (std::exchange(noDisplayLogged, false)) qInfo() << "A display is up; the login-window worker goes on";
        }
        if (!loginWindow) {
            backoff.observe(0, uint(consoleUid));
            switch (otherUser.tick(consoleName, uint(consoleUid), uint(::getuid()))) {
            case KRdp::OtherUserQuiet::Verdict::QuietFirst:
                qInfo() << "Another user owns the console; this worker waits quietly (fast user switching is not supported)";
                return;
            case KRdp::OtherUserQuiet::Verdict::Quiet:
                return;
            case KRdp::OtherUserQuiet::Verdict::Proceed:
                break;
            }
        }
        if (!backoff.mayTry(clock.elapsed())) return; // the broker refused the last try: wait 1 s, 2 s, then 5 s
        // The encoder probe is VideoToolbox only (no window-server connection). R5 (probe-results.md): "the hardware-required VideoToolbox
        // encoder opens and encodes H.264 and HEVC at the login window, 30 of 30 frames each". It runs here, after the console wait.
        const KRdp::EncoderSupport::Probe &probe = KRdp::EncoderSupport::probe();
        QString error;
        const int fd = KRdp::BrokerLink::connectToBroker(parser.value(directoryOption), 0, &error);
        if (fd < 0) {
            if (error != lastError) qInfo().noquote() << "Waiting for the broker:" << error;
            lastError = error;
            return;
        }
        retry.stop();
        worker = std::make_unique<KRdp::MacWorker>(makeSource(), makeInput(),
                                                   KRdp::ConsoleWorkerWire::EncoderCaps{probe.encoders, false, probe.renderNode});
        worker->setPermissions(std::shared_ptr<KRdp::Permissions>(KRdp::Permissions::system().release()));
        worker->setBrokerGraceMs(BrokerGraceMs);
        worker->setRecoverFromCrash(std::exchange(recoverFromCrash, false));
        worker->setLoginWindow(loginWindow);
        worker->setFirstPictureSettleMs(loginWindow ? 1500 : 0);
        if (useCapture) worker->setCursorReader(KRdp::MacCursor::makeMacCursorReader()); // only the real screen has a cursor to read
        if (loginWindow && realInput) {
            worker->setLoginWindowConsoleWatch([] { return KRdp::loginWindowOnConsole(); }, KRdp::LoginWindowWatchMs);
            worker->setInputFactory(makeInput);
            worker->setLoginWindowGate([](bool atCapture) { return KRdp::readLoginWindowGate(atCapture); }); // uncached, at both points
        }
        if (KRdp::guardsRealScreen(sourceName)) { // only the worker with the real screen wakes or locks this Mac
            KRdp::SessionGuard::Options options;
            options.lockOnDisconnect = KRdp::lockAllowed(*seat, *lockOnDisconnect);
            std::unique_ptr<KRdp::SessionMarker> marker;
            if (loginWindow) marker = std::make_unique<KRdp::NullSessionMarker>(); // no home folder, no marker, no recovery lock
            else marker = std::make_unique<KRdp::FileSessionMarker>(QDir::homePath() + QStringLiteral("/Library/Application Support/Farside/session-open"));
            worker->setSessionGuard(std::make_shared<KRdp::SessionGuard>(KRdp::makeMacDisplayPower(), KRdp::makeMacScreenSession(), std::move(marker), options));
            qInfo().noquote() << "Wake and lock: lock on disconnect is" << (loginWindow ? QStringLiteral("off (login window: never)") : lockValue);
        }
        QObject::connect(worker.get(), &KRdp::MacWorker::finished, &application, [&](int code) {
            if (worker->brokerSpoke()) {
                refusalLogged = false;
                backoff.accepted();
            }
            if (KRdp::retryAfterFinish(worker->finishReason())) {
                if (worker->finishReason() == KRdp::FinishReason::NoDisplays) {
                    if (!std::exchange(noDisplayLogged, true)) qInfo() << "No display at capture time; the login-window worker waits for one";
                } else if (worker->finishReason() == KRdp::FinishReason::ConsoleUnconfirmed) {
                    // The attempt loop reads the gate again every second: it exits 0 only when a user owns the console and waits otherwise.
                    if (!std::exchange(waitingLogged, true)) qInfo() << "Waiting for the login window to be on the console";
                    QTimer::singleShot(0, &application, [&] {
                        worker.reset();
                        retry.start();
                    });
                    return;
                } else if (!std::exchange(refusalLogged, true)) {
                    qInfo() << "The broker did not accept this worker yet; trying again";
                }
                backoff.refused(clock.elapsed());
                QTimer::singleShot(0, &application, [&] {
                    worker.reset();
                    retry.start();
                });
                return;
            }
            // A pause before launchd restarts us, so a refusing broker is not hammered.
            QTimer::singleShot(1000, &application, [code] { QCoreApplication::exit(code); });
        });
        if (!worker->start(fd, quint32(::getuid()))) QCoreApplication::exit(1);
    };
    // SIGTERM/SIGINT through a pipe (no work inside the handler), the pattern of consolehost.
    static int signalPipe[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, signalPipe) != 0) {
        qCritical("cannot create the signal pipe: %s", std::strerror(errno));
        return 1;
    }
    struct sigaction action{};
    action.sa_handler = [](int) {
        const int saved = errno;
        const char byte = 1;
        [[maybe_unused]] const auto written = ::write(signalPipe[1], &byte, 1);
        errno = saved;
    };
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    ::sigaction(SIGINT, &action, nullptr);
    ::sigaction(SIGTERM, &action, nullptr);
    auto *notifier = new QSocketNotifier(signalPipe[0], QSocketNotifier::Read, &application);
    QObject::connect(notifier, &QSocketNotifier::activated, &application, [&] {
        char byte;
        [[maybe_unused]] const auto got = ::read(signalPipe[0], &byte, 1);
        qInfo() << "stop requested (signal)";
        if (worker) worker->requestStop(); // releases held input and emits finished(0)
        else QCoreApplication::exit(0);
    });
    QObject::connect(&retry, &QTimer::timeout, &application, attempt);
    retry.start();
    QTimer::singleShot(0, &application, attempt);
    return application.exec();
}
