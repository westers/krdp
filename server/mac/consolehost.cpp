// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The Console broker on macOS: RDP, TLS and PAM sign-in as on Linux; the capture worker is started by launchd and
// connects to us (MacWorkerGate); only the user signed in at the console is admitted.
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include "QtPluginPin.h"
#include <QSocketNotifier>
#include <QTimer>

#include <Server.h>

#include "BrokerAuthentication.h"
#include "BrokerCommandLine.h"
#include "BrokerStartupChecks.h"
#include "ConsoleHostController.h"
#include "HostCertificate.h"
#include "LoginWindowAllowList.h"
#include "MacConsoleSeat.h"
#include "MacWorkerGate.h"
#include "StallDetector.h"
#include "TerminateHandler.h"
#include "VideoCodecHost.h"

int main(int argc, char **argv)
{
    // This process holds sign-in passwords and the TLS key: no core file may contain them.
    // A broken pipe is an ordinary error on a socket, not a reason to die.
    ::signal(SIGPIPE, SIG_IGN);
    const rlimit noCore{0, 0};
    if (::setrlimit(RLIMIT_CORE, &noCore) != 0) {
        // A root process with passwords and the TLS key must not run with core files possible.
        std::fprintf(stderr, "farside-console-host: cannot disable core files: %s\n", std::strerror(errno));
        return 1;
    }
    KRdp::dropQtPluginEnvironment();
    QCoreApplication application(argc, argv);
    KRdp::pinQtLibraryPaths(QStringLiteral("PlugIns")); // beside the broker, never Homebrew or QT_PLUGIN_PATH
    if (KRdp::printLibraryPathsIfAsked(argc, argv)) return 0;
    KRdp::installTerminateHandler("farside-console-host");
    KRdp::StallDetector stallDetector(&application);
    stallDetector.start();
    application.setApplicationName(QStringLiteral("farside-console-host"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Farside console host for macOS."));
    parser.addHelpOption();
    const QCommandLineOption workerOption(QStringLiteral("worker"), QStringLiteral("The paired worker bundle; only a process with its code signature is admitted."),
                                          QStringLiteral("path"));
    const QCommandLineOption runtimeOption(QStringLiteral("runtime-directory"), QStringLiteral("Root-owned worker socket directory."),
                                           QStringLiteral("path"), QStringLiteral("/private/var/run/farside"));
    parser.addOption(workerOption);
    KRdp::BrokerCommandLine::addCommonOptions(parser, KRdp::BrokerCommandLine::Route::Console, {runtimeOption}, "3391");
    parser.process(application);

    if (geteuid() != 0) {
        qCritical("farside-console-host must run as root");
        return 1;
    }
    const auto authentication = KRdp::BrokerAuthentication::readFile(parser.value(QStringLiteral("authentication-policy")),
                                                                     parser.isSet(QStringLiteral("authentication-policy")));
    if (!authentication.policy) {
        qCritical().noquote() << authentication.error;
        return 1;
    }
    auto common = KRdp::BrokerCommandLine::parseCommonOptions(parser);
    if (!common || parser.value(workerOption).isEmpty() || common->certificate.isEmpty() || common->certificateKey.isEmpty()) {
        parser.showHelp(1);
    }
    if (!KRdp::BrokerStartupChecks::validAddressAndTlsPaths(common->address, common->certificate, common->certificateKey)) {
        qCritical("%s", KRdp::BrokerStartupChecks::invalidOptionsMessage(false));
        return 1;
    }
    const KRdp::ServerCertificate::Paths certificatePaths{common->certificate, common->certificateKey};
    if (!KRdp::ensureHostCertificate(certificatePaths, "farside-console-host")) return 1;
    if (!KRdp::BrokerStartupChecks::tlsFilesUsable(false, common->certificate, common->certificateKey)) return 1;

    KRdp::Server server;
    server.setAddress(QHostAddress(common->address));
    server.setPort(common->port);
    server.setTlsCertificate(std::filesystem::path(common->certificate.toStdString()));
    server.setTlsCertificateKey(std::filesystem::path(common->certificateKey.toStdString()));
    if (!KRdp::BrokerAuthentication::apply(server, authentication.policy->route(KRdp::BrokerAuthentication::Desktop::Console))) return 1;
    server.setStandardClientMedia(false);

    const QString workerPath = parser.value(workerOption);
    {
        QString error;
        const QString requirement = KRdp::PeerCodeCheck::designatedRequirement(workerPath, &error);
        if (requirement.isEmpty()) {
            qCritical().noquote() << "The worker at" << workerPath << "is not signed:" << error;
            return 1;
        }
        qInfo().noquote() << "Worker requirement:" << requirement;
        if (requirement.contains(QLatin1String("cdhash"))) {
            qWarning() << "The worker is signed ad hoc: every rebuild loses its macOS permissions. Sign with scripts/mac/make-signing-identity.sh";
        }
    }
    KRdp::MacWorkerGate gate(parser.value(runtimeOption), 0, [workerPath](const KRdp::PeerCodeCheck::Peer &peer, QString *why) {
        return KRdp::PeerCodeCheck::matches(peer, workerPath, true, why);
    });
    QString error;
    if (!gate.listen(&error)) {
        qCritical().noquote() << error;
        return 1;
    }
    KRdp::ConsoleHostController::WorkerLauncher launcher;
    launcher.signal = [&gate](const QString &name, int signal) { gate.signalWorker(name, signal); };
    launcher.await = [&gate](const auto &target, auto &endpoint, QString *name, QString *why) { return gate.await(target, endpoint, name, why); };
    KRdp::LoginWindowAllowList::Source allowList(QString::fromLatin1(KRdp::LoginWindowAllowList::DefaultPath), KRdp::LoginWindowAllowList::systemLookup());
    KRdp::ConsoleHostController host(&server, launcher, parser.value(runtimeOption));
    QObject::connect(&gate, &KRdp::MacWorkerGate::workerExited, &host, &KRdp::ConsoleHostController::workerExited, Qt::QueuedConnection);
    KRdp::MacConsoleSeat::Watcher seat;
    QObject::connect(&seat, &KRdp::MacConsoleSeat::Watcher::sessionsChanged, &host, &KRdp::ConsoleHostController::setSeatSessions);
    host.setLoginWindowUids([&allowList] { return allowList.uids(); });
    allowList.uids(); // reads the file once now, so a missing or unsafe list is logged at start
    host.setOwnerOnly(true);
    host.setWorkerReadyLimit(15000);
    host.setHandOverReadyLimit(45000);
    host.setHostFeatures({.devices = false, .pointerCapture = false, .replaceScreens = false, .deskActivity = false,
                         .topology = false, .platform = QStringLiteral("macos")});
    host.setClipboardDirection(KRdp::ConsoleClipboardPolicy::Direction::Off);
    host.setClipboardFiles(KRdp::ConsoleClipboardPolicy::Direction::Off);
    host.setVideoQualityPolicy(quint8(common->quality), common->adaptiveQuality);
    KRdp::VideoCodecHost videoHost{KRdp::EncoderSupport::probe(), common->softwareEncoding,
                                   KRdp::parseHostAv1Tiles(common->av1Tiles, "farside-console-host")};
    videoHost.ceiling = KRdp::resolveHostCeiling(common->softwareEncoding, common->ceilingAvc, common->ceilingHevc, common->ceilingAv1);
    videoHost.clientQualityMax = common->clientQualityMax;
    qInfo().noquote() << "Console host video encoders:" << KRdp::EncoderSupport::describe(videoHost.probe);
    host.setVideoCodecHost(videoHost);

    if (!server.start()) return 1;
    seat.start();
    host.start();
    QTimer certificateRenewal;
    certificateRenewal.setInterval(std::chrono::hours(12));
    QObject::connect(&certificateRenewal, &QTimer::timeout, &application, [certificatePaths] {
        KRdp::ensureHostCertificate(certificatePaths, "farside-console-host");
    });
    certificateRenewal.start();
    // Self-pipe: QCoreApplication::quit() is not async-signal-safe.
    static int signalPipe[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, signalPipe) != 0) {
        // Without the pipe SIGINT/SIGTERM would not stop us cleanly (the default action would kill us mid-write).
        qCritical("cannot create the signal pipe: %s", std::strerror(errno));
        return 1;
    } else {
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
        QObject::connect(notifier, &QSocketNotifier::activated, &application, [] { QCoreApplication::quit(); });
    }
    KRdp::StallDetector::setPhase("event loop");
    return application.exec();
}
