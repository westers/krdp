// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QSet>
#include <QTest>

#include <algorithm>

#include <winpr/input.h>

#include "MacKeymap.h"

using namespace KRdp;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;
namespace Media = KRdp::MacKeymap::Media;

namespace
{
/** The same arithmetic as InputHandler::keyboardEvent: RDP scancode (+ extended bit) to the kernel evdev number. */
quint32 evdevFor(unsigned scancode, bool extended)
{
    auto virtualCode = GetVirtualKeyCodeFromVirtualScanCode(extended ? (scancode | KBDEXT) : scancode, 4);
    virtualCode = extended ? (virtualCode | KBDEXT) : virtualCode;
    return GetKeycodeFromVirtualKeyCode(virtualCode, WINPR_KEYCODE_TYPE_EVDEV);
}

quint16 codeOf(quint32 evdev)
{
    const auto key = MacKeymap::forEvdev(evdev);
    return key ? key->code : quint16(0xFFFF);
}
}

class MacKeymapTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theTablesAreSortedDisjointAndEveryTargetIsUsedOnce()
    {
        const QList<quint32> mapped = MacKeymap::mappedEvdev();
        const QList<quint32> unmapped = MacKeymap::unmappedEvdev();
        QVERIFY(mapped.size() > 100);
        QVERIFY(std::is_sorted(mapped.cbegin(), mapped.cend()));
        QVERIFY(std::is_sorted(unmapped.cbegin(), unmapped.cend()));
        QCOMPARE(QSet<quint32>(mapped.cbegin(), mapped.cend()).size(), mapped.size()); // no evdev number twice
        QCOMPARE(QSet<quint32>(unmapped.cbegin(), unmapped.cend()).size(), unmapped.size());
        QSet<quint32> targets;
        const QSet<quint32> aliases{70, 99, 119}; // ScrollLock, PrintScreen, Pause share F14, F13, F15 with the real F keys on purpose (Ruling R16)
        for (const quint32 evdev : mapped) {
            QVERIFY(!MacKeymap::deliberatelyUnmapped(evdev));
            const auto key = MacKeymap::forEvdev(evdev);
            QVERIFY(key);
            if (aliases.contains(evdev)) continue;
            const quint32 identity = key->isMedia() ? (0x10000u | key->media) : key->code; // a system key has no key code of its own
            QVERIFY2(!targets.contains(identity), qPrintable(QStringLiteral("two evdev numbers map to the same Mac key, second is %1").arg(evdev)));
            targets.insert(identity);
        }
        for (const quint32 evdev : unmapped) QVERIFY(!MacKeymap::forEvdev(evdev));
    }

    void lettersDigitsAndTheMainBlockMatchTheMacCodes()
    {
        QCOMPARE(codeOf(30), quint16(Key::ANSI_A)); // KEY_A
        QCOMPARE(codeOf(16), quint16(Key::ANSI_Q));
        QCOMPARE(codeOf(44), quint16(Key::ANSI_Z));
        QCOMPARE(codeOf(2), quint16(Key::ANSI_1));
        QCOMPARE(codeOf(11), quint16(Key::ANSI_0));
        QCOMPARE(codeOf(57), quint16(Key::Space));
        QCOMPARE(codeOf(28), quint16(Key::Return));
        QCOMPARE(codeOf(14), quint16(Key::Delete)); // Backspace
        QCOMPARE(codeOf(1), quint16(Key::Escape));
        QCOMPARE(codeOf(15), quint16(Key::Tab));
        QCOMPARE(codeOf(41), quint16(Key::ANSI_Grave));
        QCOMPARE(codeOf(43), quint16(Key::ANSI_Backslash));
        QCOMPARE(codeOf(86), quint16(Key::ISO_Section));
        QCOMPARE(codeOf(58), quint16(Key::CapsLock));
    }

    void modifiersMapToTheMacModifiersAndCarryTheirFlag()
    {
        struct Row {
            quint32 evdev;
            quint16 code;
            quint64 flag;
        };
        const Row rows[] = {
            {29, Key::Control, Flag::Control},   {97, Key::RightControl, Flag::Control},
            {42, Key::Shift, Flag::Shift},       {54, Key::RightShift, Flag::Shift},
            {56, Key::Option, Flag::Alternate},  {100, Key::RightOption, Flag::Alternate},
            {125, Key::Command, Flag::Command},  {126, Key::RightCommand, Flag::Command},
        };
        QSet<quint32> modifierKeys;
        for (const Row &row : rows) {
            const auto key = MacKeymap::forEvdev(row.evdev);
            QVERIFY(key);
            QCOMPARE(key->code, row.code);
            QCOMPARE(key->modifier, row.flag);
            modifierKeys.insert(row.evdev);
        }
        for (const quint32 evdev : MacKeymap::mappedEvdev()) {
            if (!modifierKeys.contains(evdev)) QCOMPARE(MacKeymap::forEvdev(evdev)->modifier, quint64(0)); // Caps Lock included
        }
    }

    void navigationKeypadAndFunctionKeys()
    {
        QCOMPARE(codeOf(103), quint16(Key::UpArrow));
        QCOMPARE(codeOf(108), quint16(Key::DownArrow));
        QCOMPARE(codeOf(105), quint16(Key::LeftArrow));
        QCOMPARE(codeOf(106), quint16(Key::RightArrow));
        QCOMPARE(codeOf(102), quint16(Key::Home));
        QCOMPARE(codeOf(107), quint16(Key::End));
        QCOMPARE(codeOf(104), quint16(Key::PageUp));
        QCOMPARE(codeOf(109), quint16(Key::PageDown));
        QCOMPARE(codeOf(111), quint16(Key::ForwardDelete));
        QCOMPARE(codeOf(110), quint16(Key::Help)); // Insert: the Mac keyboard has Help in that place
        QCOMPARE(codeOf(82), quint16(Key::ANSI_Keypad0));
        QCOMPARE(codeOf(79), quint16(Key::ANSI_Keypad1));
        QCOMPARE(codeOf(75), quint16(Key::ANSI_Keypad4));
        QCOMPARE(codeOf(73), quint16(Key::ANSI_Keypad9));
        QCOMPARE(codeOf(83), quint16(Key::ANSI_KeypadDecimal));
        QCOMPARE(codeOf(96), quint16(Key::ANSI_KeypadEnter));
        QCOMPARE(codeOf(98), quint16(Key::ANSI_KeypadDivide));
        QCOMPARE(codeOf(55), quint16(Key::ANSI_KeypadMultiply));
        QCOMPARE(codeOf(74), quint16(Key::ANSI_KeypadMinus));
        QCOMPARE(codeOf(78), quint16(Key::ANSI_KeypadPlus));
        QCOMPARE(codeOf(59), quint16(Key::F1));
        QCOMPARE(codeOf(68), quint16(Key::F10));
        QCOMPARE(codeOf(87), quint16(Key::F11));
        QCOMPARE(codeOf(88), quint16(Key::F12));
        QCOMPARE(codeOf(183), quint16(Key::F13));
        QCOMPARE(codeOf(190), quint16(Key::F20));
    }

    // Decision D4: the keys a PC has and a Mac has not. Each stand-in is a Ruling (R16 to R18); a wrong one is one table row.
    void lockKeysMenuAndJisKeysUseTheirStandIns()
    {
        QCOMPARE(codeOf(69), quint16(Key::ANSI_KeypadClear)); // NumLock
        QCOMPARE(codeOf(70), quint16(Key::F14)); // ScrollLock
        QCOMPARE(codeOf(99), quint16(Key::F13)); // PrintScreen
        QCOMPARE(codeOf(119), quint16(Key::F15)); // Pause
        QCOMPARE(codeOf(139), quint16(Key::ContextualMenu)); // Menu
        QCOMPARE(codeOf(89), quint16(Key::JIS_Underscore)); // Ro
        QCOMPARE(codeOf(90), quint16(Key::JIS_Kana)); // Katakana
        QCOMPARE(codeOf(121), quint16(Key::JIS_KeypadComma)); // keypad comma
        for (const quint32 evdev : {69u, 70u, 99u, 119u, 139u, 89u, 90u, 121u}) {
            QVERIFY(!MacKeymap::forEvdev(evdev)->isMedia());
            QVERIFY(!MacKeymap::deliberatelyUnmapped(evdev));
        }
    }

    void mediaKeysMapToSystemKeyTypesAndStopStaysUnmapped()
    {
        struct Row {
            quint32 evdev;
            quint8 media;
        };
        const Row rows[] = {{113, Media::Mute}, {114, Media::SoundDown}, {115, Media::SoundUp}, {163, Media::Next},
                            {164, Media::Play}, {165, Media::Previous}, {224, Media::BrightnessDown}, {225, Media::BrightnessUp}};
        for (const Row &row : rows) {
            const auto key = MacKeymap::forEvdev(row.evdev);
            QVERIFY2(key, qPrintable(QString::number(row.evdev)));
            QVERIFY(key->isMedia());
            QCOMPARE(key->media, row.media);
            QCOMPARE(key->modifier, quint64(0));
        }
        QVERIFY(!MacKeymap::forEvdev(30)->isMedia());
        QVERIFY(!MacKeymap::forEvdev(166)); // Stop: macOS has no system key for it (Ruling R19)
        QVERIFY(MacKeymap::deliberatelyUnmapped(166));
    }

    // The kernel numbers the table is keyed by are what WinPR really produces (the 2b plan believed this; here it is checked).
    void winprProducesTheKernelNumbersTheTableAssumes()
    {
        QCOMPARE(evdevFor(0x1E, false), 30u); // A
        QCOMPARE(evdevFor(0x1D, false), 29u); // left Ctrl
        QCOMPARE(evdevFor(0x1D, true), 97u); // right Ctrl
        QCOMPARE(evdevFor(0x5B, true), 125u); // left Windows
        QCOMPARE(evdevFor(0x5C, true), 126u); // right Windows
        QCOMPARE(evdevFor(0x38, true), 100u); // right Alt (AltGr)
        QCOMPARE(evdevFor(0x4B, true), 105u); // Left arrow
        QCOMPARE(evdevFor(0x4B, false), 75u); // keypad 4
        QCOMPARE(evdevFor(0x1C, true), 96u); // keypad Enter
        QCOMPARE(evdevFor(0x3B, false), 59u); // F1
    }

    // Every key an RDP client can send is either in the table or on the deliberate list: nothing falls through unseen.
    void everyKeyWinprCanProduceIsMappedOrDeliberatelyUnmapped()
    {
        int seen = 0;
        for (const bool extended : {false, true}) {
            for (unsigned scancode = 1; scancode < 0x80; ++scancode) {
                const quint32 evdev = evdevFor(scancode, extended);
                if (evdev == 0) continue; // no Linux key either: the server drops it before the wire
                ++seen;
                const bool mapped = MacKeymap::forEvdev(evdev).has_value();
                const bool unmapped = MacKeymap::deliberatelyUnmapped(evdev);
                QVERIFY2(mapped != unmapped, qPrintable(QStringLiteral("evdev %1 (scancode 0x%2%3) is %4")
                                                           .arg(evdev).arg(scancode, 0, 16).arg(QString::fromLatin1(extended ? " extended" : ""))
                                                           .arg(QString::fromLatin1(mapped ? "both mapped and unmapped" : "neither mapped nor listed as unmapped"))));
            }
        }
        QVERIFY(seen > 120);
    }

    void usCharactersTypeWithAndWithoutShift()
    {
        const auto a = MacKeymap::usKeyForCharacter(U'a');
        QVERIFY(a);
        QCOMPARE(a->code, quint16(Key::ANSI_A));
        QVERIFY(!a->shift);
        const auto bigA = MacKeymap::usKeyForCharacter(U'A');
        QCOMPARE(bigA->code, quint16(Key::ANSI_A));
        QVERIFY(bigA->shift);
        QCOMPARE(MacKeymap::usKeyForCharacter(U'1')->code, quint16(Key::ANSI_1));
        QVERIFY(!MacKeymap::usKeyForCharacter(U'1')->shift);
        QCOMPARE(MacKeymap::usKeyForCharacter(U'!')->code, quint16(Key::ANSI_1));
        QVERIFY(MacKeymap::usKeyForCharacter(U'!')->shift);
        QCOMPARE(MacKeymap::usKeyForCharacter(U'_')->code, quint16(Key::ANSI_Minus));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'{')->code, quint16(Key::ANSI_LeftBracket));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'|')->code, quint16(Key::ANSI_Backslash));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'"')->code, quint16(Key::ANSI_Quote));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'~')->code, quint16(Key::ANSI_Grave));
        QCOMPARE(MacKeymap::usKeyForCharacter(U'?')->code, quint16(Key::ANSI_Slash));
        QCOMPARE(MacKeymap::usKeyForCharacter(U' ')->code, quint16(Key::Space));
        QVERIFY(!MacKeymap::usKeyForCharacter(U' ')->shift);
        // Every printable ASCII character has a key, nothing else does.
        for (char32_t c = 0x20; c <= 0x7E; ++c) QVERIFY2(MacKeymap::usKeyForCharacter(c), qPrintable(QString::number(quint32(c))));
        QVERIFY(!MacKeymap::usKeyForCharacter(U'\0'));
        QVERIFY(!MacKeymap::usKeyForCharacter(U'\n'));
        QVERIFY(!MacKeymap::usKeyForCharacter(0x7F));
        QVERIFY(!MacKeymap::usKeyForCharacter(0xE9)); // e with acute: no U.S. key
        QVERIFY(!MacKeymap::usKeyForCharacter(0x20AC));
    }

    void keysymsBecomeCharactersOrControlKeys()
    {
        QCOMPARE(*MacKeymap::characterForKeysym(0x41), char32_t(U'A'));
        QCOMPARE(*MacKeymap::characterForKeysym(0xE9), char32_t(0xE9));
        QCOMPARE(*MacKeymap::characterForKeysym(0x010020AC), char32_t(0x20AC)); // euro sign
        QCOMPARE(*MacKeymap::characterForKeysym(0x0101F600), char32_t(0x1F600)); // beyond the BMP
        QVERIFY(!MacKeymap::characterForKeysym(0));
        QVERIFY(!MacKeymap::characterForKeysym(0x1F)); // control
        QVERIFY(!MacKeymap::characterForKeysym(0x80)); // C1 control
        QVERIFY(!MacKeymap::characterForKeysym(0xFF0D)); // Return is a key, not a character
        QVERIFY(!MacKeymap::characterForKeysym(0x0100D800)); // a surrogate
        QVERIFY(!MacKeymap::characterForKeysym(0x01110000)); // beyond Unicode
        QVERIFY(!MacKeymap::characterForKeysym(0xFFFFFFFF));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF08)->code, quint16(Key::Delete));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF09)->code, quint16(Key::Tab));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF0D)->code, quint16(Key::Return));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFF1B)->code, quint16(Key::Escape));
        QCOMPARE(MacKeymap::keyForControlKeysym(0xFFFF)->code, quint16(Key::ForwardDelete));
        QVERIFY(!MacKeymap::keyForControlKeysym(0x41));
        QVERIFY(!MacKeymap::keyForControlKeysym(0xFF51)); // Left arrow keysym: not text
    }
};

QTEST_GUILESS_MAIN(MacKeymapTest)
#include "MacKeymapTest.moc"
