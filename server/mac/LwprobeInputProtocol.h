// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B.
// Pure parts (no Apple header) of the login-window input path: what the worker sends its input helper, how it decodes it, when
// the path is chosen, and the two rate limits. Everything here is marked "lwprobe: removed in plan B" as a whole.
#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include <optional>

#include "InputPlanner.h"
#include "LoginWindowProbeGuard.h"
#include "LwprobeRoute.h"

namespace KRdp::LwprobeInput
{
/** One request from the worker to its helper: a fixed 20-byte frame (magic, type, down, button, keyCode, pad, flags, x, y), little endian. */
struct Message
{
    enum class Type : quint8 { Key = 1, Pointer = 2, Button = 3, Scroll = 4 };
    Type type = Type::Key;
    bool down = false; ///< Key and Button
    quint8 button = 0; ///< Button: 0 left, 1 right
    quint16 keyCode = 0; ///< Key: macOS virtual key code; Button: the click state (1 single, 2 double, 3 triple)
    quint32 flags = 0; ///< the modifiers held after this event (CGEventFlags and NX device-independent flags agree on these bits)
    qint32 x = 0; ///< Pointer and Button: global point; Scroll: pixels, horizontal
    qint32 y = 0; ///< Pointer and Button: global point; Scroll: pixels, vertical
    bool operator==(const Message &) const = default;
};

inline constexpr int FrameSize = 20;
inline constexpr quint8 Magic = 0xA5;

/** The helper's exit codes the parent logs. */
enum HelperExit : int
{
    ExitUsage = 2,
    ExitNoConsoleSession = 5, ///< no IOConsoleUsers entry on the console, or its uid/gid is not a usable id
    ExitDropFailed = 6,
    ExitOpenFailed = 7,
    ExitConsoleChanged = 8, ///< a post returned kIOReturnNotPrivileged: the console uid changed, restart to read it again
    ExitParentGone = 9,
};

inline void put32(QByteArray &out, quint32 value)
{
    for (int i = 0; i < 4; ++i) out.append(char((value >> (8 * i)) & 0xff));
}

inline quint32 get32(const char *in)
{
    quint32 value = 0;
    for (int i = 0; i < 4; ++i) value |= quint32(quint8(in[i])) << (8 * i);
    return value;
}

inline QByteArray encode(const Message &message)
{
    QByteArray out;
    out.reserve(FrameSize);
    out.append(char(Magic));
    out.append(char(message.type));
    out.append(char(message.down ? 1 : 0));
    out.append(char(message.button));
    out.append(char(message.keyCode & 0xff));
    out.append(char(message.keyCode >> 8));
    out.append(char(0));
    out.append(char(0));
    put32(out, message.flags);
    put32(out, quint32(message.x));
    put32(out, quint32(message.y));
    return out;
}

/** Exactly FrameSize bytes with the magic, a known type, a 0/1 down flag, a left/right button and zero padding; else nothing. */
inline std::optional<Message> decode(const QByteArray &frame)
{
    if (frame.size() != FrameSize || quint8(frame[0]) != Magic) return std::nullopt;
    const quint8 type = quint8(frame[1]);
    if (type < quint8(Message::Type::Key) || type > quint8(Message::Type::Scroll)) return std::nullopt;
    const quint8 down = quint8(frame[2]);
    const quint8 button = quint8(frame[3]);
    if (down > 1 || button > 1 || frame[6] != 0 || frame[7] != 0) return std::nullopt;
    Message message;
    message.type = Message::Type(type);
    message.down = down == 1;
    message.button = button;
    message.keyCode = quint16(quint8(frame[4]) | (quint8(frame[5]) << 8));
    message.flags = get32(frame.constData() + 8);
    message.x = qint32(get32(frame.constData() + 12));
    message.y = qint32(get32(frame.constData() + 16));
    return message;
}

/** The planned event as a request, or nothing for what this path does not post (text, media keys, middle/back/forward buttons). */
inline std::optional<Message> fromPlanned(const PlannedEvent &event)
{
    Message message;
    message.flags = quint32(event.flags & 0xffffffffu);
    switch (event.kind) {
    case PlannedEvent::Kind::Key:
        message.type = Message::Type::Key;
        message.down = event.down;
        message.keyCode = event.keyCode;
        return message;
    case PlannedEvent::Kind::MouseMove:
    case PlannedEvent::Kind::MouseDrag: // the button is already down: the pointer simply moves
        message.type = Message::Type::Pointer;
        message.x = qint32(qRound(event.point.x()));
        message.y = qint32(qRound(event.point.y()));
        return message;
    case PlannedEvent::Kind::MouseButton:
        if (event.button > 1) return std::nullopt;
        message.type = Message::Type::Button;
        message.down = event.down;
        message.button = event.button;
        message.keyCode = quint16(qBound(1, event.clickState, 3));
        message.x = qint32(qRound(event.point.x()));
        message.y = qint32(qRound(event.point.y()));
        return message;
    case PlannedEvent::Kind::Scroll:
        message.type = Message::Type::Scroll;
        message.x = event.scrollX;
        message.y = event.scrollY;
        return message;
    case PlannedEvent::Kind::Text:
    case PlannedEvent::Kind::MediaKey:
        return std::nullopt;
    }
    return std::nullopt;
}

/** The eight modifier keys (Shift, Control, Option, Command, Caps Lock, left and right): they travel as NX_FLAGSCHANGED, not as key down/up. */
inline bool isModifierKeyCode(quint16 code)
{
    switch (code) {
    case 54: case 55: // right and left Command
    case 56: case 60: // left and right Shift
    case 57:          // Caps Lock
    case 58: case 61: // left and right Option
    case 59: case 62: // left and right Control
        return true;
    default:
        return false;
    }
}

/**
 * Is the login-window input helper the poster of this worker? Only with the route switched on, as root, with nobody signed in
 * (the same two-signal-free test the probe's console lookup gives: no name or "loginwindow", uid 0). Anything else keeps CGEventPoster.
 */
inline bool useLoginWindowHelper(bool routeOn, uint effectiveUid, const QString &consoleUser, uint consoleUid)
{
    return routeOn && effectiveUid == 0 && consoleIsLoginWindow(consoleUser, consoleUid);
}

/** At most one yes per \a intervalMs (the caller passes a monotonic clock): the helper restart (5 s) and the log lines. */
class Throttle
{
public:
    explicit Throttle(qint64 intervalMs)
        : m_interval(intervalMs)
    {
    }
    bool allow(qint64 nowMs)
    {
        if (m_used && nowMs - m_last < m_interval) return false;
        m_used = true;
        m_last = nowMs;
        return true;
    }

private:
    qint64 m_interval;
    qint64 m_last = 0;
    bool m_used = false;
};

inline constexpr qint64 RestartIntervalMs = 5000;
inline constexpr qint64 LogIntervalMs = 5000;
}
