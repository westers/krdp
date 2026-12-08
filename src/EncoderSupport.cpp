// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include "EncoderSupport.h"

#include "krdp_logging.h"

#include <QStringList>

#include <algorithm>
#include <optional>

namespace KRdp::EncoderSupport
{
namespace
{
using CodecPolicy::Backends;
using CodecPolicy::Encoders;
using CodecPolicy::Family;

std::optional<Backends> parseBackends(const QString &value)
{
    if (value == QLatin1String("none")) return Backends{};
    if (value == QLatin1String("hw")) return Backends{true, false};
    if (value == QLatin1String("sw")) return Backends{false, true};
    if (value == QLatin1String("hw+sw") || value == QLatin1String("sw+hw")) return Backends{true, true};
    return std::nullopt;
}
}

bool softwareForced()
{
    const QByteArray value = qgetenv("FARSIDE_FORCE_SOFTWARE_ENCODING");
    return !value.isEmpty() && value != "0";
}

bool applyOverride(Encoders &encoders, const QString &spec)
{
    Encoders result = encoders;
    for (const QString &item : spec.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const auto parts = item.trimmed().split(QLatin1Char('='));
        if (parts.size() != 2) return false;
        const auto backends = parseBackends(parts.at(1).trimmed().toLower());
        if (!backends) return false;
        const QString codec = parts.at(0).trimmed().toLower();
        Backends *target = codec == QLatin1String("avc") ? &result.avc
            : codec == QLatin1String("hevc")             ? &result.hevc
            : codec == QLatin1String("av1")              ? &result.av1
                                                         : nullptr;
        if (!target) return false;
        const bool live = target->liveBitrate; // a property of the encoder, not of the override
        *target = *backends;
        target->liveBitrate = live;
    }
    encoders = result;
    return true;
}

namespace
{
bool nvidiaHas(const QList<NvidiaEncoder> &list, Family family)
{
    return std::any_of(list.begin(), list.end(), [family](const NvidiaEncoder &e) {
        return e.family == family && e.usable;
    });
}
}

Probe assemble(const Inputs &in)
{
    Probe result;
    result.nvidia = in.nvidia;
    result.nvidiaNote = in.nvidiaNote;
    const std::array<Family, 3> families{Family::Avc, Family::Hevc, Family::Av1};
    for (std::size_t i = 0; i < families.size(); ++i) {
        const Family family = families[i];
        const bool vaapi = !in.forcedSoftware && (family == Family::Avc ? in.vaapi.avc : family == Family::Hevc ? in.vaapi.hevc : in.vaapi.av1);
        // NVENC only supplies a codec VA-API cannot: the capture GPU stays the encoder where it can (Hal's AMD),
        // and the NVIDIA GPU is not touched for it (device policy and load balancing are a later slice).
        const bool nvenc = !in.forcedSoftware && !vaapi && nvidiaHas(in.nvidia, family);
        Backends &b = result.encoders.of(family);
        b.hardware = (vaapi || nvenc) && in.kpipewireHardware[i];
        b.software = in.software[i];
        b.liveBitrate = b.software && in.liveBitrate[i];
        if (b.hardware) {
            (family == Family::Avc ? result.avcHardwareVia : family == Family::Hevc ? result.hevcHardwareVia : result.av1HardwareVia) = vaapi ? QStringLiteral("vaapi") : QStringLiteral("nvenc");
        }
    }
    for (std::size_t i = 0; i < families.size(); ++i) {
        const Family family = families[i];
        result.labels.software[i] = {in.softwareBackend[i], {}, {}};
        const QString via = result.hardwareVia(family);
        if (via.isEmpty()) continue;
        CodecPolicy::EncoderLabel label{via, {}, {}};
        if (via == QLatin1String("nvenc")) {
            const auto found = std::find_if(in.nvidia.begin(), in.nvidia.end(), [family](const NvidiaEncoder &e) { return e.family == family && e.usable; });
            if (found != in.nvidia.end()) {
                label.device = found->pciId;
                label.deviceName = found->name;
            }
        }
        result.labels.hardware[i] = label;
    }
    result.avc444Hardware = in.chroma444 && result.encoders.avc.hardware && result.avcHardwareVia == QLatin1String("vaapi");
    result.renderNode = in.forcedSoftware ? QString() : in.vaapi.node;
    if (result.renderNode.isEmpty() && !in.forcedSoftware) {
        for (const auto &e : in.nvidia) {
            if (e.usable && result.hardwareVia(e.family) == QLatin1String("nvenc")) {
                result.renderNode = QStringLiteral("NVENC %1 %2").arg(e.name, e.pciId);
                break;
            }
        }
    }
    if (!in.overrideSpec.isEmpty()) {
        if (applyOverride(result.encoders, in.overrideSpec)) {
            result.avc444Hardware = result.avc444Hardware && result.encoders.avc.hardware;
            qCInfo(KRDP) << "FARSIDE_ENCODERS override:" << in.overrideSpec;
        } else {
            qCWarning(KRDP) << "Ignoring an invalid FARSIDE_ENCODERS value:" << in.overrideSpec;
        }
    }
    return result;
}

LayoutControl::VideoCapabilities videoCapabilities(const Probe &probe, CodecPolicy::SoftwareEncoding mode)
{
    LayoutControl::VideoCapabilities video;
    video.softwareEncoding = QString::fromLatin1(CodecPolicy::softwareEncodingName(mode));
    const auto &e = probe.encoders;
    video.codecs.append({QStringLiteral("avc420"), e.avc.hardware, e.avc.software});
    if (probe.avc444Hardware) {
        video.codecs.append({QStringLiteral("avc444"), true, false});
    }
    const bool softwareUsable = mode != CodecPolicy::SoftwareEncoding::Never;
    const auto offer = [&](const char *name, const Backends &b) {
        if (b.hardware || (softwareUsable && b.software)) {
            video.codecs.append({QString::fromLatin1(name), b.hardware, softwareUsable && b.software});
        }
    };
    offer("hevc", e.hevc);
    offer("av1", e.av1);
    return video;
}

LayoutControl::VideoCapabilities videoCapabilities(const Probe &probe, CodecPolicy::SoftwareEncoding mode, const CodecPolicy::SoftwareAllowance &allowance)
{
    LayoutControl::VideoCapabilities video;
    video.softwareEncoding = QString::fromLatin1(CodecPolicy::softwareEncodingName(mode));
    video.preferences = 1;
    video.clientQuality = 1; // OPT-066
    video.softwareAvc = QString::fromLatin1(CodecPolicy::allowanceName(Family::Avc, allowance.avc));
    video.softwareHevc = QString::fromLatin1(CodecPolicy::allowanceName(Family::Hevc, allowance.hevc));
    video.softwareAv1 = QString::fromLatin1(CodecPolicy::allowanceName(Family::Av1, allowance.av1));
    const auto &e = probe.encoders;
    // AVC420 is always offered: software H.264 is the last resort even when the ceiling says so.
    video.codecs.append({QStringLiteral("avc420"), e.avc.hardware, e.avc.software});
    if (probe.avc444Hardware) {
        video.codecs.append({QStringLiteral("avc444"), true, false});
    }
    const auto offer = [&](const char *name, const Backends &b, bool softwareUsable) {
        if (b.hardware || (softwareUsable && b.software)) {
            video.codecs.append({QString::fromLatin1(name), b.hardware, softwareUsable && b.software});
        }
    };
    offer("hevc", e.hevc, allowance.hevc);
    offer("av1", e.av1, allowance.av1);
    for (const Family family : {Family::Avc, Family::Hevc, Family::Av1}) {
        const Backends &b = e.of(family);
        const QString codec = QString::fromLatin1(CodecPolicy::familyName(family));
        if (b.hardware) {
            const auto &label = probe.labels.of(family, true);
            video.encoders.append({codec, label.backend, true, label.device, label.deviceName});
        }
        if (b.software && (family == Family::Avc || allowance.allows(family))) {
            video.encoders.append({codec, probe.labels.of(family, false).backend, false, {}, {}});
        }
    }
    return video;
}

QString describe(const Probe &probe)
{
    const auto one = [](const char *name, const Backends &b, const QString &via) {
        const QString hw = via == QLatin1String("nvenc") ? QStringLiteral("hw(nvenc)") : QStringLiteral("hw");
        const QString backends = b.hardware && b.software ? hw + QStringLiteral("+sw")
            : b.hardware                                  ? hw
            : b.software                                  ? QStringLiteral("sw")
                                                          : QStringLiteral("none");
        return QStringLiteral("%1 %2").arg(QLatin1String(name), backends);
    };
    QString text = QStringList{one("avc", probe.encoders.avc, probe.avcHardwareVia), one("hevc", probe.encoders.hevc, probe.hevcHardwareVia), one("av1", probe.encoders.av1, probe.av1HardwareVia)}.join(QStringLiteral(", "));
    text += probe.avc444Hardware ? QStringLiteral(", avc444 hw") : QStringLiteral(", avc444 none");
    if (!probe.renderNode.isEmpty()) {
        text += QStringLiteral(" on %1").arg(probe.renderNode);
    }
    if (softwareForced()) {
        text += QStringLiteral(" (FARSIDE_FORCE_SOFTWARE_ENCODING)");
    }
    return text;
}
}
