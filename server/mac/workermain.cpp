// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// farside-worker: started by launchd in the console user's session, connects to the broker and retries until
// one is there that expects it.
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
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

#include "BrokerLink.h"
#include "CGEventPoster.h"
#include "EncoderSupport.h"
#include "InputSourceChoice.h"
#include "LoginWindowProbe.h"
#include "LwprobeIohidPoster.h" // lwprobe: removed in plan B
#include "MacInputEnvironment.h"
#include "MacWorker.h"
#include "Permissions.h"
#include "PlannedInputSink.h"
#include "FileSessionMarker.h"
#include "MacSystem.h"
#include "SessionGuard.h"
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
    if (KRdp::wantsLoginWindowProbe(argc, argv)) { // throwaway (login-window plan A), removed at the end of plan B
        QStringList rest;
        for (int i = 3; i < argc; ++i) rest << QString::fromLocal8Bit(argv[i]);
        return KRdp::runLoginWindowProbe(argv[2], rest);
    }
    // lwprobe: removed in plan B. The login-window test route's input helper (a child of this binary), then the route worker's
    // wait for a session on the console; both are no-ops without FARSIDE_LWPROBE_ALLOW_ROOT_WORKER=1.
    if (KRdp::wantsLwprobeInputHelper(argc, argv)) return KRdp::runLwprobeInputHelper(argc, argv);
    KRdp::lwprobePrepareWorker();
    // The worker's memory holds the screen: no core files.
    ::signal(SIGPIPE, SIG_IGN); // a vanished broker is a write error, not a signal death
    const rlimit noCore{0, 0};
    if (::setrlimit(RLIMIT_CORE, &noCore) != 0) qWarning("cannot disable core files: %s", std::strerror(errno));
    // A timestamp on every line: the live gate reads its timings (idle period, lock delay, flaps) from worker.log. Mac worker only.
    qSetMessagePattern(QStringLiteral("%{time yyyy-MM-ddTHH:mm:ss.zzz} %{type} %{message}"));
    QCoreApplication application(argc, argv);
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
    const bool useCapture = sourceName == QLatin1String("capture");
    const bool realInput = KRdp::usesRealInput(sourceName); // only capture ever posts input

    const KRdp::EncoderSupport::Probe &probe = KRdp::EncoderSupport::probe();
    std::unique_ptr<KRdp::MacWorker> worker;
    QTimer retry;
    retry.setInterval(1000);
    QString lastError;
    const auto makeSource = [useCapture]() -> std::unique_ptr<KRdp::FrameSource> {
        if (useCapture) return std::make_unique<KRdp::ScreenCaptureKitSource>();
        return std::make_unique<KRdp::TestPatternSource>();
    };
    // Real input only with real capture: a test-pattern worker (the tests, old scripts) never moves this Mac's pointer.
    const auto makeInput = [realInput]() -> std::unique_ptr<KRdp::InputSink> {
        if (!realInput) return std::make_unique<LoggingInput>();
        if (KRdp::lwprobeLoginWindowInputSelected()) { // lwprobe: removed in plan B (this block)
            qInfo() << "Input: events are posted to the login window through IOHIDPostEvent from a helper";
            return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeLwprobeIohidPoster(), KRdp::makeMacInputEnvironment());
        }
        qInfo() << "Input: events are posted to this Mac through CGEvent";
        return std::make_unique<KRdp::PlannedInputSink>(KRdp::makeCGEventPoster(), KRdp::makeMacInputEnvironment());
    };
    const auto attempt = [&] {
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
        if (KRdp::guardsRealScreen(sourceName)) { // only the worker with the real screen wakes or locks this Mac
            KRdp::SessionGuard::Options options;
            options.lockOnDisconnect = *lockOnDisconnect;
            worker->setSessionGuard(std::make_shared<KRdp::SessionGuard>(
                KRdp::makeMacDisplayPower(), KRdp::makeMacScreenSession(),
                std::make_unique<KRdp::FileSessionMarker>(QDir::homePath() + QStringLiteral("/Library/Application Support/Farside/session-open")),
                options));
            qInfo().noquote() << "Wake and lock: lock on disconnect is" << lockValue;
        }
        QObject::connect(worker.get(), &KRdp::MacWorker::finished, &application, [&application](int code) {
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
