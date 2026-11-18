#include "PhysicalInputWatcher.h"
#include "FarsideEnv.h"
#include "PrivateExecutionContext.h"
// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include <cerrno>
#include <csignal>
#include <filesystem>
#include <sys/socket.h>
#include <unistd.h>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTimer>

#include <chrono>

#include <RdpConnection.h>
#include <Server.h>

#include "ClipboardTransfer.h"
#include "ConsoleHostController.h"
#include "ConsoleSeatWatcher.h"
#include "ConsoleWorkerLauncher.h"
#include "BrokerAuthentication.h"
#include "BrokerCommandLine.h"
#include "BrokerStartupChecks.h"
#include "VaapiDriverMode.h"
#include "HostCertificate.h"
#include "StallDetector.h"
#include "SystemdNotify.h"
#include "TerminateHandler.h"
#include "VideoCodecHost.h"
#include "BrokerHostPublicSnapshot.h"

int main(int argc, char **argv)
{
    // REVIEW-S2: no core file may hold a user's password or the TLS key (see PrivateExecutionContext.h); first thing in main.
    switch (KRdp::enterBrokerExecutionContext()) {
    case KRdp::BrokerContext::Failed:
        qCritical("%s: cannot make the process non-dumpable; refusing to start", "farside-console-host");
        return 1;
    case KRdp::BrokerContext::DumpableByMarker:
        qWarning("%s: core dumps are ALLOWED by %s; passwords and the TLS key can reach a core file. Remove the marker after the diagnosis.", "farside-console-host", KRdp::BrokerCoreDumpMarker);
        break;
    case KRdp::BrokerContext::NotDumpable:
        break;
    }
    // OPT-055 K6.1/K6.4: name an escaped exception and abort (keeps the core), and tell systemd the
    // main thread is alive before anything slow runs.
    KRdp::installTerminateHandler("farside-console-host");
    KRdp::SystemdNotify::ping();
    QCoreApplication application(argc, argv);
    // K6.1/K6.2: a main-thread timer keeps pinging once the event loop runs (explicit pings cover
    // the startup before it does); the stall detector logs what the main thread is blocked in.
    KRdp::StallDetector::setPhase("startup");
    KRdp::SystemdNotify watchdog(&application);
    watchdog.start();
    KRdp::StallDetector stallDetector(&application);
    stallDetector.start();
    Farside::warnLegacyEnvironment();
    application.setApplicationName(QStringLiteral("farside-console-host"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Persistent physical-console RDP host."));
    parser.addHelpOption();
    const QCommandLineOption workerOption(QStringLiteral("worker"), QStringLiteral("Installed farside-console-worker executable."), QStringLiteral("path"));
    const QCommandLineOption runtimeOption(QStringLiteral("runtime-directory"), QStringLiteral("Host-owned worker socket directory."), QStringLiteral("path"), QStringLiteral("/run/farside-console"));
    const QCommandLineOption vaapiDriverOption(QStringLiteral("vaapi-driver"), QStringLiteral("VaapiDriverMode for the capture workers: auto, off, radeonsi, iHD or i965."), QStringLiteral("mode"), QStringLiteral("auto"));
    parser.addOption(workerOption);
    KRdp::BrokerCommandLine::addCommonOptions(parser, KRdp::BrokerCommandLine::Route::Console, {runtimeOption});
    parser.addOption(vaapiDriverOption);
    parser.process(application);

    if (geteuid() != 0) {
        qCritical("farside-console-host must run as root to enter selected logind sessions");
        return 1;
    }
    const auto authentication = KRdp::BrokerAuthentication::readFile(parser.value(QStringLiteral("authentication-policy")), parser.isSet(QStringLiteral("authentication-policy")));
    if (!authentication.policy) {
        qCritical().noquote() << authentication.error;
        return 1;
    }

    const auto common = KRdp::BrokerCommandLine::parseCommonOptions(parser);
    const auto vaapiDriver = KRdp::VaapiDriverMode::normalize(parser.value(vaapiDriverOption));
    if (!common || parser.value(workerOption).isEmpty() || common->certificate.isEmpty() || common->certificateKey.isEmpty() || !vaapiDriver) {
        parser.showHelp(1);
    }
    // The same address and TLS checks the Virtual broker makes (a numeric listen address, absolute clean certificate and key paths).
    if (!KRdp::BrokerStartupChecks::validAddressAndTlsPaths(common->address, common->certificate, common->certificateKey)) {
        qCritical("%s", KRdp::BrokerStartupChecks::invalidOptionsMessage(false));
        return 1;
    }
    // AUD-FIX7: the host keeps its own certificate valid (created when missing, renewed when
    // expired or within 30 days of it, a valid one kept) (AUD-K3).
    const KRdp::ServerCertificate::Paths certificatePaths{common->certificate, common->certificateKey};
    if (!KRdp::ensureHostCertificate(certificatePaths, "farside-console-host")) {
        return 1;
    }
    if (!KRdp::BrokerStartupChecks::tlsFilesUsable(false, common->certificate, common->certificateKey)) return 1;

    KRdp::Server server;
    server.setAddress(QHostAddress(common->address));
    server.setPort(common->port);
    server.setTlsCertificate(std::filesystem::path(common->certificate.toStdString()));
    server.setTlsCertificateKey(std::filesystem::path(common->certificateKey.toStdString()));
    if (!KRdp::BrokerAuthentication::apply(server, authentication.policy->route(KRdp::BrokerAuthentication::Desktop::Console))) return 1;
    server.setStandardClientMedia(common->standardClientMedia);
    if (common->cameraLoopbackDevice != QLatin1String("none")) server.setCameraLoopbackDevice(common->cameraLoopbackDevice);

    KRdp::ConsoleSeatWatcher seat;
    KRdp::ConsoleWorkerLauncher launcher(parser.value(workerOption));
    launcher.setVaapiDriverMode(*vaapiDriver);
    qInfo().noquote() << "Console host worker VaapiDriverMode:" << *vaapiDriver;
    launcher.setSessionLookup([&seat](const QString &id) {
        return seat.session(id);
    });
    KRdp::ConsoleHostController host(&server,
                                     {[&launcher](const auto &target, const auto &socketName, const auto &token, QString *error) {
                                          return launcher.launch(target, socketName, token, error);
                                      },
                                      [&launcher](const QString &socketName, int signal) {
                                          launcher.signalWorker(socketName, signal);
                                      }},
                                     parser.value(runtimeOption));
    QObject::connect(&launcher, &KRdp::ConsoleWorkerLauncher::workerExited,
                     &host, &KRdp::ConsoleHostController::workerExited, Qt::QueuedConnection);
    QObject::connect(&seat, &KRdp::ConsoleSeatWatcher::sessionsChanged, &host, &KRdp::ConsoleHostController::setSeatSessions);
    KRdp::PhysicalInputWatcher physicalInput;
    QObject::connect(&physicalInput, &KRdp::PhysicalInputWatcher::activity, &host, &KRdp::ConsoleHostController::physicalInputActivity);
    physicalInput.start();
    host.setClipboardDirection(common->clipboardDirection);
    qInfo().noquote() << "Console host clipboard direction:" << KRdp::ConsoleClipboardPolicy::directionName(common->clipboardDirection);
    host.setClipboardFiles(common->clipboardFiles);
    host.setClipboardFileCeiling(common->clipboardFileCeiling);
    host.setClipboardFileMinFreeBytes(common->clipboardFileMinFree);
    qInfo().noquote() << "Console host clipboard files:" << KRdp::ConsoleClipboardPolicy::directionName(common->clipboardFiles) << "max rate" << common->clipboardFileMaxRate << "reserve" << common->clipboardFileMinFreeText;
    host.setAudioPriorityDefault(common->preferAudioQuality);
    host.setUserSettingsReader(KRdp::BrokerUserSettings::readUser);
    host.setVideoQualityPolicy(quint8(common->quality), common->adaptiveQuality);
    // AUD-FIX7: what `capabilities.video` offers and the controlling connection's codec policy
    // starts from; the worker probes its own encoders and replaces this once it reports.
    KRdp::SystemdNotify::ping(); // K6.1: the encoder probe opens real devices and can be slow
    KRdp::EncoderSupport::applyProcessOverrides();
    KRdp::VideoCodecHost videoHost{KRdp::EncoderSupport::probe(), common->softwareEncoding,
                                   KRdp::parseHostAv1Tiles(common->av1Tiles, "farside-console-host")};
    videoHost.ceiling = KRdp::resolveHostCeiling(common->softwareEncoding, common->ceilingAvc, common->ceilingHevc, common->ceilingAv1);
    videoHost.clientQualityMax = common->clientQualityMax;
    qInfo().noquote() << "Console host video encoders:" << KRdp::EncoderSupport::describe(videoHost.probe) << "- SoftwareEncoding"
                      << KRdp::CodecPolicy::softwareEncodingName(videoHost.mode) << "- software ceilings avc"
                      << KRdp::CodecPolicy::allowanceName(KRdp::CodecPolicy::Family::Avc, videoHost.ceiling->avc) << "hevc"
                      << KRdp::CodecPolicy::allowanceName(KRdp::CodecPolicy::Family::Hevc, videoHost.ceiling->hevc) << "av1"
                      << KRdp::CodecPolicy::allowanceName(KRdp::CodecPolicy::Family::Av1, videoHost.ceiling->av1) << "- AV1 tiles"
                      << KRdp::CodecPolicy::av1TilesName(videoHost.av1Tiles);
    host.setVideoCodecHost(videoHost);
    {
        // OPT-062 S3: let the settings page see what this host can encode (best effort; the next start tries again).
        QString problem;
        if (!KRdp::BrokerHostPublicSnapshot::updateVideoEncoders(KRdp::BrokerHostPublicSnapshot::defaultDirectory(), KRdp::BrokerHostSettings::Scope::Console, KRdp::publicVideoEncoders(videoHost.probe), false, &problem))
            qInfo().noquote() << "Host settings snapshot not updated with the encoders:" << problem;
    }
    if (!server.start()) {
        return 1;
    }
    host.start();
    seat.start();
    QTimer certificateRenewal;
    certificateRenewal.setInterval(std::chrono::hours(12));
    QObject::connect(&certificateRenewal, &QTimer::timeout, &application, [certificatePaths] {
        KRdp::ensureHostCertificate(certificatePaths, "farside-console-host");
    });
    certificateRenewal.start();
    // Self-pipe: QCoreApplication::quit() is not async-signal-safe. On quit
    // the launcher's destructor sends SIGTERM to the worker, which restores
    // the outputs it changed before it exits.
    static int signalPipe[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, signalPipe) == 0) {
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
        QObject::connect(notifier, &QSocketNotifier::activated, &application, [] {
            QCoreApplication::quit();
        });
    }
    KRdp::SystemdNotify::ping(); // K6.1: immediately before the event loop takes over
    KRdp::StallDetector::setPhase("event loop");
    return application.exec();
}
