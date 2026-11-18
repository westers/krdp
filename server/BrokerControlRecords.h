// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <optional>

#include "ClipboardFilePacing.h"
#include "ConsoleClipboardPolicy.h"
#include "ConsoleWorkerWire.h"
#include "LayoutControl.h"

/**
 * OPT-084 X-A3: the KRDPCTL replies the two brokers (ConsoleHostController, VirtualSessionTransport) used to build by hand with a
 * literal `{"v", 1}`, in one place. Each builder returns exactly the object the call site built before (BrokerControlRecordsTest
 * compares the serialised bytes with the old literal), so nothing on the wire changes. `v` is LayoutControl::ProtocolVersion (1);
 * `console-screens-request` v2 (OPT-060 M-3) has its own constant.
 *
 * Not shared with the client repo (the client has its own parsers); the protocol's own records stay in src/LayoutControl.
 */
namespace KRdp::BrokerControlRecords
{
inline constexpr int ConsoleScreensV2 = 2;

namespace Detail
{
inline QJsonObject withVersion(const QString &type, int version = LayoutControl::ProtocolVersion)
{
    return QJsonObject{{QStringLiteral("type"), type}, {QStringLiteral("v"), version}};
}
}

/// `{"type":"error","v":1,"request":<request>,"code":...,"message":...}`: a refusal of one request type.
inline QJsonObject requestError(const QString &request, const QString &code, const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("error"));
    record.insert(QStringLiteral("request"), request);
    record.insert(QStringLiteral("code"), code);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `{"type":"error","v":1,"code":...,"message":...}`: no request named (the Virtual transport's "unsupported").
inline QJsonObject error(const QString &code, const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("error"));
    record.insert(QStringLiteral("code"), code);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `pointer-capture-state` for a request the broker cannot honour; \a generation is the control generation as text.
inline QJsonObject pointerCaptureUnavailable(const QJsonValue &id, const QString &generation)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("pointer-capture-state"));
    record.insert(QStringLiteral("supported"), false);
    record.insert(QStringLiteral("id"), id);
    record.insert(QStringLiteral("generation"), generation);
    record.insert(QStringLiteral("error"), QStringLiteral("Pointer capture is unavailable or this connection no longer controls the desktop."));
    return record;
}

/// `console-screens-request` v1 refused: `ok:false` and a message.
inline QJsonObject consoleScreensRequestRefused(const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-request"));
    record.insert(QStringLiteral("ok"), false);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `console-screens-request` v1 taken: `ok:true`, no message.
inline QJsonObject consoleScreensRequestAccepted()
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-request"));
    record.insert(QStringLiteral("ok"), true);
    return record;
}

/// `console-screens-request` v2 refused: `ok:false`, the refusal code and a message (the caller may add more keys).
inline QJsonObject consoleScreensRequestV2Refused(const QString &refusal, const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-request"), ConsoleScreensV2);
    record.insert(QStringLiteral("ok"), false);
    record.insert(QStringLiteral("refusal"), refusal);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `console-screens-request` v2 taken with a refusal code and message to show (a prediction that did not allow the mapping).
inline QJsonObject consoleScreensRequestV2Predicted(const QString &refusal, const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-request"), ConsoleScreensV2);
    record.insert(QStringLiteral("ok"), true);
    record.insert(QStringLiteral("refusal"), refusal);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `console-screens-request` v2 taken: `ok:true` only (the caller adds `message` and more).
inline QJsonObject consoleScreensRequestV2Accepted()
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-request"), ConsoleScreensV2);
    record.insert(QStringLiteral("ok"), true);
    return record;
}

/// `console-screens-restore`: whether the host's screens were turned back on, and a message.
inline QJsonObject consoleScreensRestore(bool ok, const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-restore"));
    record.insert(QStringLiteral("ok"), ok);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `console-resize` reply for the client's request \a id.
inline QJsonObject consoleResize(const QString &id, bool ok, const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-resize"));
    record.insert(QStringLiteral("id"), id);
    record.insert(QStringLiteral("ok"), ok);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `console-control` accepted: the action that took effect.
inline QJsonObject consoleControlOk(const QString &action)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-control"));
    record.insert(QStringLiteral("ok"), true);
    record.insert(QStringLiteral("action"), action);
    return record;
}

/// `console-screens-view` refused.
inline QJsonObject consoleScreensViewRefused(const QString &message)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-view"));
    record.insert(QStringLiteral("ok"), false);
    record.insert(QStringLiteral("message"), message);
    return record;
}

/// `console-screens-view` taken: the surfaces that are forwarded.
inline QJsonObject consoleScreensViewSurfaces(const QJsonArray &surfaces)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("console-screens-view"));
    record.insert(QStringLiteral("ok"), true);
    record.insert(QStringLiteral("surfaces"), surfaces);
    return record;
}

/// `topology-result` of a topology request that succeeded.
inline QJsonObject topologyResult(const QJsonValue &id, const QJsonValue &topology)
{
    QJsonObject record = Detail::withVersion(QStringLiteral("topology-result"));
    record.insert(QStringLiteral("id"), id);
    record.insert(QStringLiteral("ok"), true);
    record.insert(QStringLiteral("topology"), topology);
    return record;
}

/**
 * The `capabilities.clipboard` group both brokers advertise (OPT-067, OPT-078): the administrator's clipboard \a direction and file
 * direction \a filesDirection, and the file-rate \a ceiling. Absent (nullopt) when the clipboard is off in both directions; the files
 * group is present only when a file direction survives the clipboard direction.
 */
inline std::optional<LayoutControl::ClipboardCapabilities> clipboardCapabilities(ConsoleClipboardPolicy::Direction direction,
                                                                                 ConsoleClipboardPolicy::Direction filesDirection,
                                                                                 const ClipboardFilePacing::Ceiling &ceiling)
{
    using Direction = ConsoleClipboardPolicy::Direction;
    const bool hostToClient = direction == Direction::Both || direction == Direction::HostToClient;
    const bool clientToHost = direction == Direction::Both || direction == Direction::ClientToHost;
    if (!hostToClient && !clientToHost) return std::nullopt;
    LayoutControl::ClipboardCapabilities clipboard{hostToClient, clientToHost, int(ConsoleWorkerWire::MaxClipboardBytes), true,
                                                   int(ConsoleWorkerWire::MaxClipboardImageBytes), true, int(ConsoleWorkerWire::MaxClipboardHtmlBytes)};
    // OPT-078: file copy, per direction: the host owner's ClipboardFiles AND the clipboard direction.
    const bool filesHostToClient = hostToClient && (filesDirection == Direction::Both || filesDirection == Direction::HostToClient);
    const bool filesClientToHost = clientToHost && (filesDirection == Direction::Both || filesDirection == Direction::ClientToHost);
    if (filesHostToClient || filesClientToHost) {
        LayoutControl::ClipboardCapabilities::Files files;
        files.hostToClient = filesHostToClient;
        files.clientToHost = filesClientToHost;
        files.maxMode = ceiling.kind == ClipboardFilePacing::Ceiling::Kind::Rate       ? QStringLiteral("cap")
            : ceiling.kind == ClipboardFilePacing::Ceiling::Kind::Balanced             ? QStringLiteral("balanced")
                                                                                       : QStringLiteral("auto");
        files.maxRateBytesPerSecond = qint64(ceiling.bytesPerSecond);
        clipboard.files = files;
    }
    return clipboard;
}
}
