#include "FarsideEnv.h"
#include "PrivateExecutionContext.h"
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "ClipboardTransfer.h"
#include "VirtualSessionHostController.h"
#include "VirtualSessionLaunchPlan.h"
#include "BrokerAuthentication.h"
#include "BrokerCommandLine.h"
#include "BrokerStartupChecks.h"
#include "HostCertificate.h"
#include "VideoCodecHost.h"
#include "BrokerHostPublicSnapshot.h"
#include <QCoreApplication>
#include <QTimer>
#include <chrono>
#include <QCommandLineParser>
#include <QFile>
#include <QFileInfo>
#include <QSocketNotifier>
#include <filesystem>
#include <csignal>
#include <sys/signalfd.h>
#include "TerminateHandler.h"
#include <unistd.h>

int main(int argc, char **argv)
{
    // REVIEW-S2: no core file may hold a user's password or the TLS key (see PrivateExecutionContext.h); first thing in main.
    switch (KRdp::enterBrokerExecutionContext()) {
    case KRdp::BrokerContext::Failed:
        qCritical("%s: cannot make the process non-dumpable; refusing to start", "farside-virtual-host");
        return 1;
    case KRdp::BrokerContext::DumpableByMarker:
        qWarning("%s: core dumps are ALLOWED by %s; passwords and the TLS key can reach a core file. Remove the marker after the diagnosis.", "farside-virtual-host", KRdp::BrokerCoreDumpMarker);
        break;
    case KRdp::BrokerContext::NotDumpable:
        break;
    }
    KRdp::installTerminateHandler("farside-virtual-host"); // OPT-055 K6.4 (no watchdog here: env -i strips NOTIFY_SOCKET)
    // Block termination before Qt/FreeRDP start threads; consume it on the event
    // loop rather than invoking Qt inside an async POSIX signal handler.
    sigset_t terminationMask;
    sigemptyset(&terminationMask); sigaddset(&terminationMask, SIGTERM); sigaddset(&terminationMask, SIGINT);
    if (sigprocmask(SIG_BLOCK, &terminationMask, nullptr)) return 1;
    QCoreApplication application(argc, argv);
    Farside::warnLegacyEnvironment();
    application.setApplicationName(QStringLiteral("farside-virtual-host"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Persistent virtual-desktop RDP broker; does not attach to the physical console."));
    parser.addHelpOption();
    KRdp::BrokerCommandLine::addCommonOptions(parser, KRdp::BrokerCommandLine::Route::Virtual);
    parser.process(application);
    if (getuid() || geteuid()) { qCritical("Virtual host requires an explicit root service invocation"); return 1; }
    const auto authentication = KRdp::BrokerAuthentication::readFile(parser.value(QStringLiteral("authentication-policy")), parser.isSet(QStringLiteral("authentication-policy")));
    if (!authentication.policy) { qCritical().noquote() << authentication.error; return 1; }
    const auto common = KRdp::BrokerCommandLine::parseCommonOptions(parser);
    if (!parser.positionalArguments().isEmpty() || !common || !KRdp::BrokerStartupChecks::validAddressAndTlsPaths(common->address, common->certificate, common->certificateKey)) {
        qCritical("%s", KRdp::BrokerStartupChecks::invalidOptionsMessage(true)); return 1;
    }
    const QHostAddress address(common->address);
    const auto &certificate = common->certificate;
    const auto &key = common->certificateKey;
    // AUD-FIX7: the host keeps its own certificate valid (created when missing, renewed when
    // expired or within 30 days of it, a valid one kept) (AUD-K3).
    const KRdp::ServerCertificate::Paths certificatePaths{certificate, key};
    if (!KRdp::ensureHostCertificate(certificatePaths, "farside-virtual-host")) return 1;
    if (!KRdp::BrokerStartupChecks::tlsFilesUsable(true, certificate, key)) return 1;
    const int fd = signalfd(-1, &terminationMask, SFD_CLOEXEC | SFD_NONBLOCK);
    if (fd < 0) { qCritical("Cannot establish termination signal handling"); return 1; }
    QFile signalFile;
    if (!signalFile.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) { close(fd); return 1; }
    QSocketNotifier notifier(fd, QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, &application, [&] {
        signalfd_siginfo signal{};
        if (read(fd, &signal, sizeof(signal)) == sizeof(signal)) application.quit();
    });
    QString error;
    auto journal = KRdp::VirtualSessionJournal::open(&error);
    if (!journal) { qCritical().noquote() << error; return 1; }
    // Destruction order: detach hosts/transports, then server, then journal lease.
    KRdp::Server server;
    server.setAddress(address); server.setPort(common->port);
    server.setTlsCertificate(std::filesystem::path(certificate.toStdString()));
    server.setTlsCertificateKey(std::filesystem::path(key.toStdString()));
    if (!KRdp::BrokerAuthentication::apply(server, authentication.policy->route(KRdp::BrokerAuthentication::Desktop::Virtual))) return 1;
    server.setStandardClientMedia(common->standardClientMedia);
    if (common->cameraLoopbackDevice != QLatin1String("none")) server.setCameraLoopbackDevice(common->cameraLoopbackDevice);
    KRdp::VirtualSessionHostController host(&server, {});
    host.setCameraLoopbackDevice(server.cameraLoopbackDevice());
    host.setClipboardDirection(common->clipboardDirection);
    qInfo().noquote() << "Virtual host clipboard direction:" << KRdp::ConsoleClipboardPolicy::directionName(common->clipboardDirection);
    host.setClipboardFiles(common->clipboardFiles, common->clipboardFileCeiling);
    host.setClipboardFileMinFreeBytes(common->clipboardFileMinFree);
    qInfo().noquote() << "Virtual host clipboard files:" << KRdp::ConsoleClipboardPolicy::directionName(common->clipboardFiles) << "max rate" << common->clipboardFileMaxRate;
    host.setVideoQualityPolicy(quint8(common->quality), common->adaptiveQuality);
    host.setAudioPriorityDefault(common->preferAudioQuality);
    host.setUserSettingsReader(KRdp::BrokerUserSettings::readUser);
    // User preferences (including this field) are one validated transaction.
    host.setStockClientPolicy([](quint32) { return KRdp::VirtualStockClient::Policy::AttachOrCreate; });
    // AUD-FIX7: what `capabilities.video` offers and each connection's codec policy starts from;
    // a desktop's worker probes its own encoders and replaces this estimate once it reports.
    KRdp::EncoderSupport::applyProcessOverrides();
    KRdp::VideoCodecHost videoHost{KRdp::EncoderSupport::probe(), common->softwareEncoding,
                                   KRdp::parseHostAv1Tiles(common->av1Tiles, "farside-virtual-host")};
    videoHost.ceiling = KRdp::resolveHostCeiling(common->softwareEncoding, common->ceilingAvc, common->ceilingHevc, common->ceilingAv1);
    videoHost.clientQualityMax = common->clientQualityMax;
    qInfo().noquote() << "Virtual host video encoders:" << KRdp::EncoderSupport::describe(videoHost.probe) << "- SoftwareEncoding"
                      << KRdp::CodecPolicy::softwareEncodingName(videoHost.mode) << "- software ceilings avc"
                      << KRdp::CodecPolicy::allowanceName(KRdp::CodecPolicy::Family::Avc, videoHost.ceiling->avc) << "hevc"
                      << KRdp::CodecPolicy::allowanceName(KRdp::CodecPolicy::Family::Hevc, videoHost.ceiling->hevc) << "av1"
                      << KRdp::CodecPolicy::allowanceName(KRdp::CodecPolicy::Family::Av1, videoHost.ceiling->av1) << "- AV1 tiles"
                      << KRdp::CodecPolicy::av1TilesName(videoHost.av1Tiles);
    host.setVideoCodecHost(videoHost);
    {
        // OPT-062 S3: let the settings page see what this host can encode (best effort; the next start tries again).
        QString problem;
        if (!KRdp::BrokerHostPublicSnapshot::updateVideoEncoders(KRdp::BrokerHostPublicSnapshot::defaultDirectory(), KRdp::BrokerHostSettings::Scope::Virtual, KRdp::publicVideoEncoders(videoHost.probe), false, &problem))
            qInfo().noquote() << "Host settings snapshot not updated with the encoders:" << problem;
    }
    if (!host.recover(*journal, &error) || !host.enableIndependentCreates(*journal)) {
        qCritical().noquote() << "Virtual host recovery refused:" << error; return 1;
    }
    // Never expose a listener with partially imported or unavailable journal state.
    // Individual failed desktop intents remain listed; they are not replacements.
    if (!server.start()) return 1;
    QTimer certificateRenewal;
    certificateRenewal.setInterval(std::chrono::hours(12));
    QObject::connect(&certificateRenewal, &QTimer::timeout, &application, [certificatePaths] {
        KRdp::ensureHostCertificate(certificatePaths, "farside-virtual-host");
    });
    certificateRenewal.start();
    return application.exec();
}
