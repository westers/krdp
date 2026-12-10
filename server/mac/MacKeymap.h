// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QList>
#include <QtGlobal>

#include <optional>

/**
 * The key tables of the Mac worker, plain data and no Apple header, so they are unit tested on Hal as well as on the Mac.
 * Input arrives from the broker as evdev key numbers (the kernel's KEY_* values; InputHandler turns RDP scancodes into
 * them with WinPR) or, for text the client could not express as a scancode, as X keysyms.
 */
namespace KRdp::MacKeymap
{
/** macOS virtual key codes (Carbon kVK_*) without the prefix. MacKeyCodes.def is the one list. */
namespace Key
{
enum : quint16 {
#define MACKEY(name, value) name = value,
#include "MacKeyCodes.def"
#undef MACKEY
};
}

/** CGEventFlags bits (kCGEventFlagMask*), written out so no Apple header is needed. */
namespace Flag
{
inline constexpr quint64 AlphaShift = 0x00010000;
inline constexpr quint64 Shift = 0x00020000;
inline constexpr quint64 Control = 0x00040000;
inline constexpr quint64 Alternate = 0x00080000;
inline constexpr quint64 Command = 0x00100000;
}

/** NX_KEYTYPE_* (IOKit/hidsystem/ev_keymap.h): the system keys macOS takes as system-defined events, not as key codes (Ruling R15). */
namespace Media
{
inline constexpr quint8 SoundUp = 0;
inline constexpr quint8 SoundDown = 1;
inline constexpr quint8 BrightnessUp = 2;
inline constexpr quint8 BrightnessDown = 3;
inline constexpr quint8 Mute = 7;
inline constexpr quint8 Play = 16;
inline constexpr quint8 Next = 17;
inline constexpr quint8 Previous = 18;
inline constexpr quint8 None = 0xFF; ///< not a system key
}

struct MacKey {
    quint16 code = 0;
    quint64 modifier = 0; ///< the Flag bit this key holds while down; 0 for every key that is not Shift/Control/Option/Command
    quint8 media = Media::None; ///< a system key (Media::*): then `code` is unused
    bool isMedia() const { return media != Media::None; }
};

struct UsCharacter {
    quint16 code = 0;
    bool shift = false;
};

/** The Mac key for a Linux evdev key number (Ctrl to Control, Alt to Option, Super to Command); none when it has no equivalent. */
std::optional<MacKey> forEvdev(quint32 evdev);
/** True for an evdev number the table leaves out on purpose (Ruling R19): Help, Stop, browser/mail/search keys, F21 to F24. */
bool deliberatelyUnmapped(quint32 evdev);
QList<quint32> mappedEvdev(); ///< ascending
QList<quint32> unmappedEvdev(); ///< ascending

/** The key and Shift state that type \a character on a U.S. layout (printable ASCII 0x20 to 0x7E); none otherwise. */
std::optional<UsCharacter> usKeyForCharacter(char32_t character);
/** BackSpace, Tab, Return, Escape and Delete keysyms as Mac keys; none for any other keysym. */
std::optional<MacKey> keyForControlKeysym(quint32 keysym);
/** The character a keysym stands for (Latin-1 keysyms are themselves, 0x01000000 | c is c); none for function keysyms and invalid values. */
std::optional<char32_t> characterForKeysym(quint32 keysym);
}
