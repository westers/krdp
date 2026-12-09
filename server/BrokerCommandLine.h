// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QList>
#include <QString>

#include <optional>

#include "ClipboardTransfer.h"
#include "CodecPolicy.h"
#include "ConsoleClipboardPolicy.h"
#include "VideoCodecHost.h"

/**
 * OPT-084 X-A2: the command-line options the Console and the Virtual broker take with the same name, value name,
 * default and validation, registered and parsed in one place. The systemd units (krdp-console-host.service.in,
 * krdp-virtual-host.service.in) pass them, so names and defaults are ABI: change one only together with the units.
 *
 * What stays in the two mains: the options of one route (`--worker`, `--runtime-directory`, `--vaapi-driver` on the
 * Console), the checks that differ (the Console prints the help and exits 1, the Virtual broker prints its refusal
 * and exits 1; only the Virtual broker rejects positional arguments; the address and TLS path checks live in
 * BrokerStartupChecks.h), reading `--authentication-policy` (done before the checks, so an unreadable policy is reported first), and
 * `--av1-tiles`, which is parsed with the broker's own name in its log line.
 */
namespace KRdp::BrokerCommandLine
{
enum class Route {
    Console,
    Virtual,
};

namespace Detail
{
inline QCommandLineOption option(const char *name, const QString &description, const char *valueName, const char *defaultValue = nullptr)
{
    return defaultValue ? QCommandLineOption(QString::fromLatin1(name), description, QString::fromLatin1(valueName), QString::fromLatin1(defaultValue))
                        : QCommandLineOption(QString::fromLatin1(name), description, QString::fromLatin1(valueName));
}

/// Help text that is the same on both routes.
inline QString text(const char *latin1)
{
    return QString::fromLatin1(latin1);
}
}

/**
 * Registers the shared options on \a parser in the order each route always listed them (so `--help` is unchanged):
 * authentication-policy, certificate, certificate-key, address, port, then \a afterPort (the Console's
 * `--runtime-directory`), then prefer-audio-quality (Console: before the quality options, Virtual: after
 * adaptive-quality), quality, client-quality-max, adaptive-quality, and the media, encoder and clipboard options.
 * \a consolePort is the Console's default port (the macOS broker passes 3391; the Linux table stays 3389).
 */
inline void addCommonOptions(QCommandLineParser &parser, Route route, const QList<QCommandLineOption> &afterPort = {}, const char *consolePort = "3389")
{
    using Detail::option;
    using Detail::text;
    const bool console = route == Route::Console;
    const QString audioPriorityHelp = console
        ? text("Default to audio-first congestion steering for the controlling client: true or false (live client overrides allowed).")
        : text("Default to audio-first congestion steering for the attached client: true or false (live client overrides allowed).");
    // Linux keeps its help text; a Console with another default (macOS: 3391) says so, since Qt does not print defaults.
    const QString portHelp = QLatin1String(consolePort) == QLatin1String("3389") ? text("Listen port.")
                                                                                  : text("Listen port (default ") + QLatin1String(consolePort) + QLatin1Char(')') + QLatin1Char('.');
    const QCommandLineOption audioPriority = option("prefer-audio-quality", audioPriorityHelp, "enabled", "false");

    parser.addOption(option("authentication-policy", text("Root-owned shared Console/Virtual authentication policy; restart to reload."), "path", "/etc/farside/authentication.json"));
    parser.addOption(option("certificate", console ? text("TLS certificate.") : text("Absolute TLS certificate path."), "path"));
    parser.addOption(option("certificate-key", console ? text("TLS private key.") : text("Absolute TLS private-key path."), "path"));
    parser.addOption(option("address", console ? text("Listen address.") : text("Numeric listen address."), "address", "0.0.0.0"));
    parser.addOption(option("port", console ? portHelp : text("Listen port, independent of the physical-console listener."), "port", console ? consolePort : "3395"));
    parser.addOptions(afterPort);
    if (console) parser.addOption(audioPriority);
    parser.addOption(option("quality", text("Maximum video quality, 0 to 100."), "quality", "80"));
    parser.addOption(option("client-quality-max", text("Highest video quality a client may request, 0 to 100 (0 = same as --quality)."), "quality", "0"));
    parser.addOption(option("adaptive-quality", text("Steer video quality under link congestion: true or false."), "enabled", "false"));
    if (!console) parser.addOption(audioPriority);
    parser.addOption(option("standard-client-media", text("Enable standard RDP audio and camera consent: true or false."), "enabled", "true"));
    parser.addOption(option("camera-loopback-device", text("V4L2 loopback path in the desktop worker, or none."), "path", "none"));
    parser.addOption(option("software-encoding", text("SoftwareEncoding for private codecs: auto, never or prefer."), "mode", "auto"));
    parser.addOption(option("software-avc", text("Software H.264 encoding: auto, allowed or last-resort (OPT-062)."), "ceiling", "auto"));
    parser.addOption(option("software-hevc", text("Software HEVC encoding: auto, allowed or never (OPT-062)."), "ceiling", "auto"));
    parser.addOption(option("software-av1", text("Software AV1 encoding: auto, allowed or never (OPT-062)."), "ceiling", "auto"));
    parser.addOption(option("av1-tiles", text("AV1 tiles for the Farside client: auto, 1, 2, 4, 8 or 16."), "tiles", "auto"));
    parser.addOption(option("clipboard-direction", text("Clipboard bridge (text, formatted text and images): both, host-to-client, client-to-host or off (OPT-067, OPT-072)."), "direction", "both"));
    parser.addOption(option("clipboard-files", text("File copy between the client and the host desktop: both, host-to-client, client-to-host or off (OPT-078)."), "direction", "both"));
    parser.addOption(option("clipboard-file-max-rate", text("The most a file transfer may take of the link: auto (no ceiling), balanced, or MB/s from 0.1 to 1000 (OPT-078)."), "rate", "auto"));
    parser.addOption(option("clipboard-file-min-free", text("Free space that must remain on the host after a file copy from the client: bytes or a number with K, M, G or T; 0 = 5% of the filesystem, at least 2 GiB and at most 8 GiB (OPT-078)."), "size", "0"));
}

/** The shared options after they passed the checks both brokers make. Strings the route checks itself stay raw. */
struct CommonOptions {
    QString certificate; ///< raw: the route decides whether empty or relative is acceptable
    QString certificateKey; ///< raw
    QString address; ///< raw: BrokerStartupChecks::validAddressAndTlsPaths()
    quint16 port = 0; ///< 1 to 65535
    int quality = 0; ///< 0 to 100
    int clientQualityMax = 0; ///< 0 to 100
    bool adaptiveQuality = false;
    bool preferAudioQuality = false;
    bool standardClientMedia = true;
    QString cameraLoopbackDevice; ///< "none" or a path under /dev/
    CodecPolicy::SoftwareEncoding softwareEncoding = CodecPolicy::SoftwareEncoding::Auto;
    CodecPolicy::CeilingSetting ceilingAvc{};
    CodecPolicy::CeilingSetting ceilingHevc{};
    CodecPolicy::CeilingSetting ceilingAv1{};
    QString av1Tiles; ///< raw: parseHostAv1Tiles() logs with the broker's own name and never refuses
    ConsoleClipboardPolicy::Direction clipboardDirection = ConsoleClipboardPolicy::Direction::Both;
    ConsoleClipboardPolicy::Direction clipboardFiles = ConsoleClipboardPolicy::Direction::Both;
    ClipboardFilePacing::Ceiling clipboardFileCeiling;
    QString clipboardFileMaxRate; ///< the text as given, for the start-up log line
    quint64 clipboardFileMinFree = 0;
    QString clipboardFileMinFreeText; ///< the text as given, for the start-up log line
};

/** nullopt when any shared option fails its check; the caller then prints its own refusal and exits 1. */
inline std::optional<CommonOptions> parseCommonOptions(const QCommandLineParser &parser)
{
    const auto value = [&parser](const char *name) { return parser.value(QString::fromLatin1(name)); };
    const auto flag = [&value](const char *name) -> std::optional<bool> {
        const QString text = value(name);
        if (text == QLatin1String("true")) return true;
        if (text == QLatin1String("false")) return false;
        return std::nullopt;
    };
    CommonOptions o;
    o.certificate = value("certificate");
    o.certificateKey = value("certificate-key");
    o.address = value("address");
    bool portOk = false;
    o.port = value("port").toUShort(&portOk);
    bool qualityOk = false;
    o.quality = value("quality").toInt(&qualityOk);
    bool clientQualityMaxOk = false;
    o.clientQualityMax = value("client-quality-max").toInt(&clientQualityMaxOk);
    const auto adaptive = flag("adaptive-quality");
    const auto audioPriority = flag("prefer-audio-quality");
    const auto standardMedia = flag("standard-client-media");
    o.cameraLoopbackDevice = value("camera-loopback-device");
    const auto softwareEncoding = parseHostSoftwareEncoding(value("software-encoding"));
    const auto ceilingAvc = parseHostCeiling(value("software-avc"), CodecPolicy::Family::Avc);
    const auto ceilingHevc = parseHostCeiling(value("software-hevc"), CodecPolicy::Family::Hevc);
    const auto ceilingAv1 = parseHostCeiling(value("software-av1"), CodecPolicy::Family::Av1);
    o.av1Tiles = value("av1-tiles");
    const auto clipboardDirection = ConsoleClipboardPolicy::parseDirection(value("clipboard-direction"));
    const auto clipboardFiles = ConsoleClipboardPolicy::parseDirection(value("clipboard-files"));
    o.clipboardFileMaxRate = value("clipboard-file-max-rate");
    const auto clipboardFileCeiling = ClipboardTransfer::parseCeiling(o.clipboardFileMaxRate);
    o.clipboardFileMinFreeText = value("clipboard-file-min-free");
    const auto clipboardFileMinFree = ClipboardTransfer::parseMinFree(o.clipboardFileMinFreeText);
    if (!portOk || o.port == 0 || !qualityOk || o.quality < 0 || o.quality > 100 || !clientQualityMaxOk || o.clientQualityMax < 0 || o.clientQualityMax > 100
        || !adaptive || !audioPriority || !standardMedia
        || (o.cameraLoopbackDevice != QLatin1String("none") && !o.cameraLoopbackDevice.startsWith(QLatin1String("/dev/")))
        || !softwareEncoding || !ceilingAvc || !ceilingHevc || !ceilingAv1 || !clipboardDirection || !clipboardFiles || !clipboardFileCeiling
        || !clipboardFileMinFree) {
        return std::nullopt;
    }
    o.adaptiveQuality = *adaptive;
    o.preferAudioQuality = *audioPriority;
    o.standardClientMedia = *standardMedia;
    o.softwareEncoding = *softwareEncoding;
    o.ceilingAvc = *ceilingAvc;
    o.ceilingHevc = *ceilingHevc;
    o.ceilingAv1 = *ceilingAv1;
    o.clipboardDirection = *clipboardDirection;
    o.clipboardFiles = *clipboardFiles;
    o.clipboardFileCeiling = *clipboardFileCeiling;
    o.clipboardFileMinFree = *clipboardFileMinFree;
    return o;
}
}
