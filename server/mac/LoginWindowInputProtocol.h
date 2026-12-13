// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Pure parts (no Apple header) of the login-window input path: what the worker sends its input helper and how it decodes it,
// the helper's answers, the held-input tracker, the two-signal console check and the two rate limits.
#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "InputPlanner.h"
#include "ConsoleSessionEntry.h"

namespace KRdp::LoginWindowInput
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
    ExitDropUnverified = 10, ///< the privilege drop did not verify (root could be regained, ids or groups differ): nothing was posted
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

/** The helper's one-byte answers: posted, or refused by the kernel (the console user id changed). */
inline constexpr quint8 AckByte = 0x06;
inline constexpr quint8 NackByte = 0x15;
/** The helper's one-byte "ready": sent once, after the console wait, the privilege drop and the HID open. */
inline constexpr quint8 ReadyByte = 0x52;
/** The parent waits this long for ReadyByte after starting a helper (a start waits for the console and opens the HID system). */
inline constexpr int HelperStartTimeoutMs = 3000;
/** The parent waits this long for an answer to one post before it replaces the helper. */
inline constexpr int AckTimeoutMs = 400;
/** The console state is read at most this often per post. */
inline constexpr int ConsoleCheckMs = 100;

/** A coordinate as the 16-bit value the kernel event takes: out of range saturates, it never wraps. */
inline qint16 clampToInt16(qint32 value)
{
    return qint16(std::clamp<qint32>(value, -32768, 32767));
}

/**
 * What is believed to be pressed. The parent keeps one across helpers: a helper that dies or hangs with a key down leaves it
 * down for the whole Mac, so the next helper first posts these releases. The helper keeps one too and releases on its way out.
 * Order of events does not matter: a repeated down counts once, an up without a down is ignored.
 */
class HeldInput
{
public:
    /** The caller notes an event only after the helper acknowledged the post: a down that never reached the kernel needs no release. */
    void note(const Message &message)
    {
        switch (message.type) {
        case Message::Type::Key:
            m_keys.erase(std::remove(m_keys.begin(), m_keys.end(), message.keyCode), m_keys.end());
            if (message.down) m_keys.push_back(message.keyCode);
            break;
        case Message::Type::Button:
            if (message.button < 2) m_button[message.button] = message.down;
            m_x = message.x;
            m_y = message.y;
            break;
        case Message::Type::Pointer:
            m_x = message.x;
            m_y = message.y;
            break;
        case Message::Type::Scroll:
            break;
        }
    }

    /** Buttons first (at the last pointer position), then keys newest first, every modifier flag cleared. */
    std::vector<Message> releases() const
    {
        std::vector<Message> out;
        for (quint8 button = 0; button < 2; ++button) {
            if (!m_button[button]) continue;
            Message up;
            up.type = Message::Type::Button;
            up.down = false;
            up.button = button;
            up.keyCode = 1;
            up.x = m_x;
            up.y = m_y;
            out.push_back(up);
        }
        for (auto it = m_keys.rbegin(); it != m_keys.rend(); ++it) {
            Message up;
            up.type = Message::Type::Key;
            up.down = false;
            up.keyCode = *it;
            up.flags = 0;
            out.push_back(up);
        }
        return out;
    }

    bool empty() const { return m_keys.empty() && !m_button[0] && !m_button[1]; }
    void clear()
    {
        m_keys.clear();
        m_button[0] = m_button[1] = false;
    }

private:
    std::vector<quint16> m_keys;
    bool m_button[2] = {false, false};
    qint32 m_x = 0;
    qint32 m_y = 0;
};

/** Two independent signals about who owns the console: the system configuration store and the registry's IOConsoleUsers. */
struct ConsoleView
{
    QString scName;
    uint scUid = 0;
    bool storeReadable = false; ///< the store read worked; an unreadable view is never the login window
    std::optional<ConsoleSessionEntry> session;
    /** The uid of the `_windowserver` account when it resolved; empty when it did not (then only uid 0 is the login window's own). */
    std::optional<qint64> windowServerUid;
};

/**
 * Whether the system configuration store's answer can be believed. \a succeeded: the call returned a name. Otherwise \a error is SCError()
 * and only "no error" and "no key" (nobody is signed in: the normal login-window answer) are readable; any other value, known or not,
 * is not. \a okCode and \a noKeyCode are kSCStatusOK and kSCStatusNoKey (passed in so this stays free of Apple headers).
 */
inline bool storeAnswerReadable(bool succeeded, int error, int okCode, int noKeyCode)
{
    return succeeded || error == okCode || error == noKeyCode;
}

/**
 * Whether a registry entry that is on the console belongs to the login window itself: login not done, and the uid is root's (after a
 * logout, R8-5) or the `_windowserver` account's (fresh boot, R8-6). A user's own entry during sign-in (uid 501, loginDone=No) is not.
 * The two values are the ones seen live; if macOS uses another uid on some path, input never starts there and the log says why.
 */
inline bool sessionIsLoginWindowOwn(const ConsoleSessionEntry &entry, const std::optional<qint64> &windowServerUid)
{
    if (!entry.uid) return false;
    return *entry.uid == 0 || (windowServerUid && *windowServerUid != 0 && *entry.uid == *windowServerUid);
}

/**
 * True only while BOTH signals say the login window is on the console. Anything missing or unreadable (the store read failed, no session entry, no
 * uid, gid or login-done flag) is "no". Typing continues only then: at sign-in the root worker lives a short time after the console moved to the
 * user, and the password's last characters must never reach the user's desktop.
 */
inline bool loginWindowStillOnConsole(const ConsoleView &view)
{
    const bool storeSaysLoginWindow = view.storeReadable && (view.scName.isEmpty() || view.scName == QLatin1String("loginwindow")) && view.scUid == 0;
    const bool registrySaysLoginWindow = view.session && view.session->onConsole && view.session->loginDone.has_value() && !*view.session->loginDone
        && consoleSessionIdProblem(*view.session) == nullptr && sessionIsLoginWindowOwn(*view.session, view.windowServerUid);
    return storeSaysLoginWindow && registrySaysLoginWindow;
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
    void setInterval(qint64 intervalMs) { m_interval = intervalMs; }

private:
    qint64 m_interval;
    qint64 m_last = 0;
    bool m_used = false;
};

/**
 * How long a failing helper waits before the next start: 5 s after the first failure, 10 s after the second, 30 s from the third on,
 * and 5 s again after one acknowledged post. A flapping helper then blocks the worker's event loop (start waits up to 3 s) a small
 * part of the time instead of most of it.
 */
class RestartBackoff
{
public:
    qint64 intervalMs() const { return m_failures <= 1 ? 5000 : (m_failures == 2 ? 10000 : 30000); }
    void noteFailure() { if (m_failures < 1000) ++m_failures; }
    void reset() { m_failures = 0; }
    int failures() const { return m_failures; }

private:
    int m_failures = 0;
};

/**
 * Persistent helper failure made visible: one error line per streak of \a Threshold consecutive failures (never one per failure), and
 * one line when delivery works again after such a streak. The lines carry a count and the helper's exit text only.
 */
class FailureStreak
{
public:
    static constexpr int Threshold = 3;
    /** The error line to log now, or empty. \a how: the helper's exit status or signal, or why the start failed. */
    QString noteFailure(const QString &how)
    {
        ++m_count;
        if (m_count != Threshold) return {};
        m_loud = true;
        return QStringLiteral("the helper failed %1 times in a row (last: %2); input is not being delivered").arg(m_count).arg(how);
    }
    /** The line to log now (a streak had been reported), or empty. */
    QString noteSuccess()
    {
        const bool wasLoud = std::exchange(m_loud, false);
        const int count = std::exchange(m_count, 0);
        if (!wasLoud) return {};
        return QStringLiteral("delivery works again after %1 failures in a row").arg(count);
    }
    int count() const { return m_count; }

private:
    int m_count = 0;
    bool m_loud = false;
};

/** At most one line per \a intervalMs for a repeated event, carrying how many happened since the last line (the helper's refused posts). */
class CountedThrottle
{
public:
    explicit CountedThrottle(qint64 intervalMs)
        : m_throttle(intervalMs)
    {
    }
    /** The number of events this line stands for (1 for the first), or 0 when nothing is to be logged now. */
    int note(qint64 nowMs)
    {
        ++m_pending;
        if (!m_throttle.allow(nowMs)) return 0;
        return std::exchange(m_pending, 0);
    }

private:
    Throttle m_throttle;
    int m_pending = 0;
};

inline constexpr qint64 RestartIntervalMs = 5000;
inline constexpr qint64 LogIntervalMs = 5000;
}
