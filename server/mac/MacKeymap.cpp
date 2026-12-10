// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacKeymap.h"

#include <algorithm>
#include <cstring>
#include <iterator>

namespace KRdp::MacKeymap
{
namespace
{
struct Entry {
    quint32 evdev;
    quint16 code;
    quint64 modifier;
    quint8 media = Media::None; ///< a system key: `code` is unused
};

// Sorted by evdev number (the kernel's KEY_*). Ctrl to Control, Alt to Option, Super to Command (Ruling R1).
constexpr Entry kTable[] = {
    {1, Key::Escape, 0},
    {2, Key::ANSI_1, 0},
    {3, Key::ANSI_2, 0},
    {4, Key::ANSI_3, 0},
    {5, Key::ANSI_4, 0},
    {6, Key::ANSI_5, 0},
    {7, Key::ANSI_6, 0},
    {8, Key::ANSI_7, 0},
    {9, Key::ANSI_8, 0},
    {10, Key::ANSI_9, 0},
    {11, Key::ANSI_0, 0},
    {12, Key::ANSI_Minus, 0},
    {13, Key::ANSI_Equal, 0},
    {14, Key::Delete, 0},
    {15, Key::Tab, 0},
    {16, Key::ANSI_Q, 0},
    {17, Key::ANSI_W, 0},
    {18, Key::ANSI_E, 0},
    {19, Key::ANSI_R, 0},
    {20, Key::ANSI_T, 0},
    {21, Key::ANSI_Y, 0},
    {22, Key::ANSI_U, 0},
    {23, Key::ANSI_I, 0},
    {24, Key::ANSI_O, 0},
    {25, Key::ANSI_P, 0},
    {26, Key::ANSI_LeftBracket, 0},
    {27, Key::ANSI_RightBracket, 0},
    {28, Key::Return, 0},
    {29, Key::Control, Flag::Control},
    {30, Key::ANSI_A, 0},
    {31, Key::ANSI_S, 0},
    {32, Key::ANSI_D, 0},
    {33, Key::ANSI_F, 0},
    {34, Key::ANSI_G, 0},
    {35, Key::ANSI_H, 0},
    {36, Key::ANSI_J, 0},
    {37, Key::ANSI_K, 0},
    {38, Key::ANSI_L, 0},
    {39, Key::ANSI_Semicolon, 0},
    {40, Key::ANSI_Quote, 0},
    {41, Key::ANSI_Grave, 0},
    {42, Key::Shift, Flag::Shift},
    {43, Key::ANSI_Backslash, 0},
    {44, Key::ANSI_Z, 0},
    {45, Key::ANSI_X, 0},
    {46, Key::ANSI_C, 0},
    {47, Key::ANSI_V, 0},
    {48, Key::ANSI_B, 0},
    {49, Key::ANSI_N, 0},
    {50, Key::ANSI_M, 0},
    {51, Key::ANSI_Comma, 0},
    {52, Key::ANSI_Period, 0},
    {53, Key::ANSI_Slash, 0},
    {54, Key::RightShift, Flag::Shift},
    {55, Key::ANSI_KeypadMultiply, 0},
    {56, Key::Option, Flag::Alternate},
    {57, Key::Space, 0},
    {58, Key::CapsLock, 0},
    {59, Key::F1, 0},
    {60, Key::F2, 0},
    {61, Key::F3, 0},
    {62, Key::F4, 0},
    {63, Key::F5, 0},
    {64, Key::F6, 0},
    {65, Key::F7, 0},
    {66, Key::F8, 0},
    {67, Key::F9, 0},
    {68, Key::F10, 0},
    {69, Key::ANSI_KeypadClear, 0}, // NumLock (Ruling R16)
    {70, Key::F14, 0}, // ScrollLock (R16)
    {71, Key::ANSI_Keypad7, 0},
    {72, Key::ANSI_Keypad8, 0},
    {73, Key::ANSI_Keypad9, 0},
    {74, Key::ANSI_KeypadMinus, 0},
    {75, Key::ANSI_Keypad4, 0},
    {76, Key::ANSI_Keypad5, 0},
    {77, Key::ANSI_Keypad6, 0},
    {78, Key::ANSI_KeypadPlus, 0},
    {79, Key::ANSI_Keypad1, 0},
    {80, Key::ANSI_Keypad2, 0},
    {81, Key::ANSI_Keypad3, 0},
    {82, Key::ANSI_Keypad0, 0},
    {83, Key::ANSI_KeypadDecimal, 0},
    {86, Key::ISO_Section, 0},
    {87, Key::F11, 0},
    {88, Key::F12, 0},
    {89, Key::JIS_Underscore, 0}, // Ro (R18)
    {90, Key::JIS_Kana, 0}, // Katakana (R18)
    {96, Key::ANSI_KeypadEnter, 0},
    {97, Key::RightControl, Flag::Control},
    {98, Key::ANSI_KeypadDivide, 0},
    {99, Key::F13, 0}, // PrintScreen (R16)
    {100, Key::RightOption, Flag::Alternate},
    {102, Key::Home, 0},
    {103, Key::UpArrow, 0},
    {104, Key::PageUp, 0},
    {105, Key::LeftArrow, 0},
    {106, Key::RightArrow, 0},
    {107, Key::End, 0},
    {108, Key::DownArrow, 0},
    {109, Key::PageDown, 0},
    {110, Key::Help, 0}, // Insert: the Mac keyboard has Help in that place
    {111, Key::ForwardDelete, 0},
    {113, 0, 0, Media::Mute}, // system keys (Ruling R15)
    {114, 0, 0, Media::SoundDown},
    {115, 0, 0, Media::SoundUp},
    {119, Key::F15, 0}, // Pause (R16)
    {121, Key::JIS_KeypadComma, 0}, // keypad comma (R18)
    {125, Key::Command, Flag::Command},
    {126, Key::RightCommand, Flag::Command},
    {139, Key::ContextualMenu, 0}, // Menu (R17)
    {163, 0, 0, Media::Next},
    {164, 0, 0, Media::Play},
    {165, 0, 0, Media::Previous},
    {183, Key::F13, 0},
    {184, Key::F14, 0},
    {185, Key::F15, 0},
    {186, Key::F16, 0},
    {187, Key::F17, 0},
    {188, Key::F18, 0},
    {189, Key::F19, 0},
    {190, Key::F20, 0},
    {224, 0, 0, Media::BrightnessDown}, // WinPR cannot produce these two; a client that sends the kernel numbers can
    {225, 0, 0, Media::BrightnessUp},
};

// Sorted. Ruling R19 (what macOS has no key for): Help 138, mail 155, bookmarks 156, back 158, forward 159, Stop 166 (no NX stop key),
// homepage 172, refresh 173, F21 to F24 191 to 194, search 217.
constexpr quint32 kUnmapped[] = {138, 155, 156, 158, 159, 166, 172, 173, 191, 192, 193, 194, 217};

// The U.S. typing tables, from the spike (evidence/2026-12-08-macos-spike/server-probe/keymap.h) where they unlocked the Mac.
constexpr char kPlainChars[] = "abcdefghijklmnopqrstuvwxyz1234567890-=[]\\;',./` ";
constexpr char kShiftChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()_+{}|:\"<>?~"; // no shifted space
constexpr quint16 kUsCodes[] = {
    Key::ANSI_A, Key::ANSI_B, Key::ANSI_C, Key::ANSI_D, Key::ANSI_E, Key::ANSI_F, Key::ANSI_G, Key::ANSI_H, Key::ANSI_I,
    Key::ANSI_J, Key::ANSI_K, Key::ANSI_L, Key::ANSI_M, Key::ANSI_N, Key::ANSI_O, Key::ANSI_P, Key::ANSI_Q, Key::ANSI_R,
    Key::ANSI_S, Key::ANSI_T, Key::ANSI_U, Key::ANSI_V, Key::ANSI_W, Key::ANSI_X, Key::ANSI_Y, Key::ANSI_Z,
    Key::ANSI_1, Key::ANSI_2, Key::ANSI_3, Key::ANSI_4, Key::ANSI_5, Key::ANSI_6, Key::ANSI_7, Key::ANSI_8, Key::ANSI_9,
    Key::ANSI_0, Key::ANSI_Minus, Key::ANSI_Equal, Key::ANSI_LeftBracket, Key::ANSI_RightBracket, Key::ANSI_Backslash,
    Key::ANSI_Semicolon, Key::ANSI_Quote, Key::ANSI_Comma, Key::ANSI_Period, Key::ANSI_Slash, Key::ANSI_Grave, Key::Space};
static_assert(sizeof(kPlainChars) - 1 == std::size(kUsCodes), "plain character table and key table differ in size");
static_assert(sizeof(kShiftChars) - 1 == std::size(kUsCodes) - 1, "shifted character table and key table differ in size");
}

std::optional<MacKey> forEvdev(quint32 evdev)
{
    const auto it = std::lower_bound(std::begin(kTable), std::end(kTable), evdev, [](const Entry &entry, quint32 value) { return entry.evdev < value; });
    if (it == std::end(kTable) || it->evdev != evdev) return std::nullopt;
    return MacKey{it->code, it->modifier, it->media};
}

bool deliberatelyUnmapped(quint32 evdev)
{
    return std::binary_search(std::begin(kUnmapped), std::end(kUnmapped), evdev);
}

QList<quint32> mappedEvdev()
{
    QList<quint32> result;
    for (const Entry &entry : kTable) result.append(entry.evdev);
    return result;
}

QList<quint32> unmappedEvdev()
{
    return QList<quint32>(std::begin(kUnmapped), std::end(kUnmapped));
}

std::optional<UsCharacter> usKeyForCharacter(char32_t character)
{
    if (character < 0x20 || character > 0x7E) return std::nullopt; // also keeps strchr from matching the terminator
    const char c = char(character);
    if (const char *p = std::strchr(kPlainChars, c)) return UsCharacter{kUsCodes[p - kPlainChars], false};
    if (const char *p = std::strchr(kShiftChars, c)) return UsCharacter{kUsCodes[p - kShiftChars], true};
    return std::nullopt;
}

std::optional<MacKey> keyForControlKeysym(quint32 keysym)
{
    switch (keysym) {
    case 0xFF08: return MacKey{Key::Delete, 0}; // BackSpace
    case 0xFF09: return MacKey{Key::Tab, 0};
    case 0xFF0D: return MacKey{Key::Return, 0};
    case 0xFF1B: return MacKey{Key::Escape, 0};
    case 0xFFFF: return MacKey{Key::ForwardDelete, 0}; // Delete
    default: return std::nullopt;
    }
}

std::optional<char32_t> characterForKeysym(quint32 keysym)
{
    if ((keysym >= 0x20 && keysym <= 0x7E) || (keysym >= 0xA0 && keysym <= 0xFF)) return char32_t(keysym);
    if ((keysym & 0xFF000000u) == 0x01000000u) {
        const quint32 c = keysym & 0x00FFFFFFu;
        if (c >= 0xA0 && c <= 0x10FFFF && !(c >= 0xD800 && c <= 0xDFFF)) return char32_t(c);
    }
    return std::nullopt;
}
}
