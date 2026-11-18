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
    const QCommandLineOption authenticationOption(QStringLiteral("authentication-policy"), QStringLiteral("Root-owned shared Console/Virtual authentication policy; restart to reload."), QStringLiteral("path"), QStringLiteral("/etc/farside/authentication.json"));
    const QCommandLineOption certificateOption(QStringLiteral("certificate"), QStringLiteral("TLS certificate."), QStringLiteral("path"));
    const QCommandLineOption keyOption(QStringLiteral("certificate-key"), QStringLiteral("TLS private key."), QStringLiteral("path"));
    const QCommandLineOption addressOption(QStringLiteral("address"), QStringLiteral("Listen address."), QStringLiteral("address"), QStringLiteral("0.0.0.0"));
    const QCommandLineOption portOption(QStringLiteral("port"), QStringLiteral("Listen port."), QStringLiteral("port"), QStringLiteral("3389"));
    const QCommandLineOption runtimeOption(QStringLiteral("runtime-directory"), QStringLiteral("Host-owned worker socket directory."), QStringLiteral("path"), QStringLiteral("/run/farside-console"));
    const QCommandLineOption audioPriorityOption(QStringLiteral("prefer-audio-quality"), QStringLiteral("Default to audio-first congestion steering for the controlling client: true or false (live client overrides allowed)."), QStringLiteral("enabled"), QStringLiteral("false"));
    const QCommandLineOption qualityOption(QStringLiteral("quality"), QStringLiteral("Maximum video quality, 0 to 100."), QStringLiteral("quality"), QStringLiteral("80"));
    const QCommandLineOption clientQualityMaxOption(QStringLiteral("client-quality-max"), QStringLiteral("Highest video quality a client may request, 0 to 100 (0 = same as --quality)."), QStringLiteral("quality"), QStringLiteral("0"));
    const QCommandLineOption adaptiveQualityOption(QStringLiteral("adaptive-quality"), QStringLiteral("Steer video quality under link congestion: true or false."), QStringLiteral("enabled"), QStringLiteral("false"));
    const QCommandLineOption standardMediaOption(QStringLiteral("standard-client-media"), QStringLiteral("Enable standard RDP audio and camera consent: true or false."), QStringLiteral("enabled"), QStringLiteral("true"));
    const QCommandLineOption cameraLoopbackOption(QStringLiteral("camera-loopback-device"), QStringLiteral("V4L2 loopback path in the desktop worker, or none."), QStringLiteral("path"), QStringLiteral("none"));
    const QCommandLineOption softwareEncodingOption(QStringLiteral("software-encoding"), QStringLiteral("SoftwareEncoding for private codecs: auto, never or prefer."), QStringLiteral("mode"), QStringLiteral("auto"));
    const QCommandLineOption softwareAvcOption(QStringLiteral("software-avc"), QStringLiteral("Software H.264 encoding: auto, allowed or last-resort (OPT-062)."), QStringLiteral("ceiling"), QStringLiteral("auto"));
    const QCommandLineOption softwareHevcOption(QStringLiteral("software-hevc"), QStringLiteral("Software HEVC encoding: auto, allowed or never (OPT-062)."), QStringLiteral("ceiling"), QStringLiteral("auto"));
    const QCommandLineOption softwareAv1Option(QStringLiteral("software-av1"), QStringLiteral("Software AV1 encoding: auto, allowed or never (OPT-062)."), QStringLiteral("ceiling"), QStringLiteral("auto"));
    const QCommandLineOption av1TilesOption(QStringLiteral("av1-tiles"), QStringLiteral("AV1 tiles for the Farside client: auto, 1, 2, 4, 8 or 16."), QStringLiteral("tiles"), QStringLiteral("auto"));
    const QCommandLineOption clipboardDirectionOption(QStringLiteral("clipboard-direction"), QStringLiteral("Clipboard bridge (text, formatted text and images): both, host-to-client, client-to-host or off (OPT-067, OPT-072)."), QStringLiteral("direction"), QStringLiteral("both"));
    const QCommandLineOption clipboardFilesOption(QStringLiteral("clipboard-files"), QStringLiteral("File copy between the client and the host desktop: both, host-to-client, client-to-host or off (OPT-078)."), QStringLiteral("direction"), QStringLiteral("both"));
    const QCommandLineOption clipboardFileMaxRateOption(QStringLiteral("clipboard-file-max-rate"), QStringLiteral("The most a file transfer may take of the link: auto (no ceiling), balanced, or MB/s from 0.1 to 1000 (OPT-078)."), QStringLiteral("rate"), QStringLiteral("auto"));
    const QCommandLineOption clipboardFileMinFreeOption(QStringLiteral("clipboard-file-min-free"), QStringLiteral("Free space that must remain on the host after a file copy from the client: bytes or a number with K, M, G or T; 0 = 5% of the filesystem, at least 2 GiB and at most 8 GiB (OPT-078)."), QStringLiteral("size"), QStringLiteral("0"));
    const QCommandLineOption vaapiDriverOption(QStringLiteral("vaapi-driver"), QStringLiteral("VaapiDriverMode for the capture workers: auto, off, radeonsi, iHD or i965."), QStringLiteral("mode"), QStringLiteral("auto"));
    parser.addOptions({workerOption, authenticationOption, certificateOption, keyOption, addressOption, portOption, runtimeOption, audioPriorityOption, qualityOption, clientQualityMaxOption, adaptiveQualityOption, standardMediaOption, cameraLoopbackOption, softwareEncodingOption, softwareAvcOption, softwareHevcOption, softwareAv1Option, av1TilesOption, clipboardDirectionOption, clipboardFilesOption, clipboardFileMaxRateOption, clipboardFileMinFreeOption, vaapiDriverOption});
    parser.process(application);

    if (geteuid() != 0) {
        qCritical("farside-console-host must run as root to enter selected logind sessions");
        return 1;
    }
    const auto authentication = KRdp::BrokerAuthentication::readFile(parser.value(authenticationOption), parser.isSet(authenticationOption));
    if (!authentication.policy) {
        qCritical().noquote() << authentication.error;
        return 1;
    }

    bool portOk = false;
    const quint16 port = parser.value(portOption).toUShort(&portOk);
    bool qualityOk = false;
    const int quality = parser.value(qualityOption).toInt(&qualityOk);
    bool clientQualityMaxOk = false;
    const int clientQualityMax = parser.value(clientQualityMaxOption).toInt(&clientQualityMaxOk);
    const auto adaptiveValue = parser.value(adaptiveQualityOption);
    const auto audioPriorityValue = parser.value(audioPriorityOption);
    const auto standardMediaValue = parser.value(standardMediaOption);
    const auto cameraLoopback = parser.value(cameraLoopbackOption);
    const auto softwareEncoding = KRdp::parseHostSoftwareEncoding(parser.value(softwareEncodingOption));
    const auto ceilingAvc = KRdp::parseHostCeiling(parser.value(softwareAvcOption), KRdp::CodecPolicy::Family::Avc);
    const auto ceilingHevc = KRdp::parseHostCeiling(parser.value(softwareHevcOption), KRdp::CodecPolicy::Family::Hevc);
    const auto ceilingAv1 = KRdp::parseHostCeiling(parser.value(softwareAv1Option), KRdp::CodecPolicy::Family::Av1);
    const auto vaapiDriver = KRdp::VaapiDriverMode::normalize(parser.value(vaapiDriverOption));
    const auto clipboardDirection = KRdp::ConsoleClipboardPolicy::parseDirection(parser.value(clipboardDirectionOption));
    const auto clipboardFiles = KRdp::ConsoleClipboardPolicy::parseDirection(parser.value(clipboardFilesOption));
    const auto clipboardFileCeiling = KRdp::ClipboardTransfer::parseCeiling(parser.value(clipboardFileMaxRateOption));
    const auto clipboardFileMinFree = KRdp::ClipboardTransfer::parseMinFree(parser.value(clipboardFileMinFreeOption));
    if (!portOk || port == 0 || parser.value(workerOption).isEmpty() || parser.value(certificateOption).isEmpty() || parser.value(keyOption).isEmpty()
        || !qualityOk || quality < 0 || quality > 100 || !clientQualityMaxOk || clientQualityMax < 0 || clientQualityMax > 100
        || (adaptiveValue != QLatin1String("true") && adaptiveValue != QLatin1String("false"))
        || (audioPriorityValue != QLatin1String("true") && audioPriorityValue != QLatin1String("false"))
        || (standardMediaValue != QLatin1String("true") && standardMediaValue != QLatin1String("false"))
        || (cameraLoopback != QLatin1String("none") && !cameraLoopback.startsWith(QLatin1String("/dev/")))
        || !softwareEncoding || !ceilingAvc || !ceilingHevc || !ceilingAv1 || !vaapiDriver || !clipboardDirection || !clipboardFiles || !clipboardFileCeiling || !clipboardFileMinFree) {
        parser.showHelp(1);
    }
    // The same address and TLS checks the Virtual broker makes (a numeric listen address, absolute clean certificate and key paths).
    if (!KRdp::BrokerStartupChecks::validAddressAndTlsPaths(parser.value(addressOption), parser.value(certificateOption), parser.value(keyOption))) {
        qCritical("%s", KRdp::BrokerStartupChecks::invalidOptionsMessage(false));
        return 1;
    }
    // AUD-FIX7: the host keeps its own certificate valid (created when missing, renewed when
    // expired or within 30 days of it, a valid one kept) (AUD-K3).
    const KRdp::ServerCertificate::Paths certificatePaths{parser.value(certificateOption), parser.value(keyOption)};
    if (!KRdp::ensureHostCertificate(certificatePaths, "farside-console-host")) {
        return 1;
    }
    if (!KRdp::BrokerStartupChecks::tlsFilesUsable(false, parser.value(certificateOption), parser.value(keyOption))) return 1;

    KRdp::Server server;
    server.setAddress(QHostAddress(parser.value(addressOption)));
    server.setPort(port);
    server.setTlsCertificate(std::filesystem::path(parser.value(certificateOption).toStdString()));
    server.setTlsCertificateKey(std::filesystem::path(parser.value(keyOption).toStdString()));
    if (!KRdp::BrokerAuthentication::apply(server, authentication.policy->route(KRdp::BrokerAuthentication::Desktop::Console))) return 1;
    server.setStandardClientMedia(standardMediaValue == QLatin1String("true"));
    if (cameraLoopback != QLatin1String("none")) server.setCameraLoopbackDevice(cameraLoopback);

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
    host.setClipboardDirection(*clipboardDirection);
    qInfo().noquote() << "Console host clipboard direction:" << KRdp::ConsoleClipboardPolicy::directionName(*clipboardDirection);
    host.setClipboardFiles(*clipboardFiles);
    host.setClipboardFileCeiling(*clipboardFileCeiling);
    host.setClipboardFileMinFreeBytes(*clipboardFileMinFree);
    qInfo().noquote() << "Console host clipboard files:" << KRdp::ConsoleClipboardPolicy::directionName(*clipboardFiles) << "max rate" << parser.value(clipboardFileMaxRateOption) << "reserve" << parser.value(clipboardFileMinFreeOption);
    host.setAudioPriorityDefault(audioPriorityValue == QLatin1String("true"));
    host.setUserSettingsReader(KRdp::BrokerUserSettings::readUser);
    host.setVideoQualityPolicy(quint8(quality), adaptiveValue == QLatin1String("true"));
    // AUD-FIX7: what `capabilities.video` offers and the controlling connection's codec policy
    // starts from; the worker probes its own encoders and replaces this once it reports.
    KRdp::SystemdNotify::ping(); // K6.1: the encoder probe opens real devices and can be slow
    KRdp::EncoderSupport::applyProcessOverrides();
    KRdp::VideoCodecHost videoHost{KRdp::EncoderSupport::probe(), *softwareEncoding,
                                   KRdp::parseHostAv1Tiles(parser.value(av1TilesOption), "farside-console-host")};
    videoHost.ceiling = KRdp::resolveHostCeiling(*softwareEncoding, *ceilingAvc, *ceilingHevc, *ceilingAv1);
    videoHost.clientQualityMax = clientQualityMax;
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
