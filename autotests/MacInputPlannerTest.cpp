// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "InputPlanner.h"

using namespace KRdp;
namespace Wire = KRdp::ConsoleWorkerWire;
namespace Flag = KRdp::MacKeymap::Flag;
namespace Key = KRdp::MacKeymap::Key;

namespace Media = KRdp::MacKeymap::Media;

namespace
{
Wire::Input key(quint32 evdev, bool down)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Key;
    input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
    input.nativeScanCode = evdev;
    return input;
}

/** A text key as InputHandler::unicodeKeyboardEvent sends it: no scancode, the X keysym in nativeVirtualKey. */
Wire::Input keysym(quint32 symbol, bool down = true)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Key;
    input.eventType = down ? QEvent::KeyPress : QEvent::KeyRelease;
    input.nativeScanCode = 0;
    input.nativeVirtualKey = symbol;
    return input;
}

constexpr InputContext Unlocked{false, true};
constexpr InputContext UnlockedOtherLayout{false, false};
constexpr InputContext LockedUs{true, true};
constexpr InputContext LockedOther{true, false};

Plan press(InputPlanner &planner, quint32 evdev, const InputContext &context = Unlocked)
{
    return planner.plan(key(evdev, true), QPointF(), 0, context);
}
Plan release(InputPlanner &planner, quint32 evdev, const InputContext &context = Unlocked)
{
    return planner.plan(key(evdev, false), QPointF(), 0, context);
}
}

class MacInputPlannerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aPressedKeyIsPostedWithItsMacCodeAndReleased()
    {
        InputPlanner planner;
        const Plan down = press(planner, 30); // KEY_A
        QVERIFY(down.refusal == Refusal::None);
        QCOMPARE(down.events.size(), 1);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::Key);
        QCOMPARE(down.events[0].keyCode, quint16(Key::ANSI_A));
        QVERIFY(down.events[0].down);
        QVERIFY(!down.events[0].autorepeat);
        QCOMPARE(down.events[0].flags, quint64(0));
        QCOMPARE(down.events[0].pauseAfterMs, quint8(0));
        QVERIFY(planner.holdsAnything());
        const Plan up = release(planner, 30);
        QCOMPARE(up.events.size(), 1);
        QCOMPARE(up.events[0].keyCode, quint16(Key::ANSI_A));
        QVERIFY(!up.events[0].down);
        QVERIFY(!planner.holdsAnything());
    }

    void modifiersAreHeldAsFlagsOnTheKeysAfterThem()
    {
        InputPlanner planner;
        const Plan win = press(planner, 125); // left Windows becomes Command
        QCOMPARE(win.events[0].keyCode, quint16(Key::Command));
        QCOMPARE(win.events[0].flags, Flag::Command); // the event that presses a modifier already carries its flag
        const Plan c = press(planner, 46); // KEY_C
        QCOMPARE(c.events[0].keyCode, quint16(Key::ANSI_C));
        QCOMPARE(c.events[0].flags, Flag::Command);
        QCOMPARE(release(planner, 46).events[0].flags, Flag::Command);
        const Plan winUp = release(planner, 125);
        QCOMPARE(winUp.events[0].keyCode, quint16(Key::Command));
        QCOMPARE(winUp.events[0].flags, quint64(0)); // and the release has already dropped it

        press(planner, 29); // Ctrl
        press(planner, 56); // Alt
        QCOMPARE(press(planner, 30).events[0].flags, Flag::Control | Flag::Alternate);
    }

    void aRepeatedPressIsAnAutoRepeatAndARepeatedModifierIsSwallowed()
    {
        InputPlanner planner;
        press(planner, 30);
        const Plan repeat = press(planner, 30);
        QCOMPARE(repeat.events.size(), 1);
        QVERIFY(repeat.events[0].down);
        QVERIFY(repeat.events[0].autorepeat);
        press(planner, 42); // Shift
        const Plan shiftAgain = press(planner, 42);
        QVERIFY(shiftAgain.events.isEmpty());
        QVERIFY(shiftAgain.refusal == Refusal::None);
        // Still one release for each key, and nothing is left afterwards.
        QCOMPARE(release(planner, 30).events.size(), 1);
        QCOMPARE(release(planner, 42).events.size(), 1);
        QVERIFY(!planner.holdsAnything());
    }

    void aReleaseOfAKeyThatWasNeverPressedIsSilent()
    {
        InputPlanner planner;
        const Plan up = release(planner, 30);
        QVERIFY(up.events.isEmpty());
        QVERIFY(up.refusal == Refusal::None);
    }

    void keysWithoutAMacEquivalentAreRefusedNotPosted()
    {
        InputPlanner planner;
        for (const quint32 evdev : {138u, 155u, 166u, 191u, 217u, 4000u, 0xFFFFFFFFu}) { // Help, mail, Stop, F21, search: no Mac key (R19)
            const Plan plan = press(planner, evdev);
            QVERIFY2(plan.events.isEmpty(), qPrintable(QString::number(evdev)));
            QVERIFY(plan.refusal == Refusal::UnmappedKey);
        }
        QVERIFY(!planner.holdsAnything());
        // No scancode and no keysym at all.
        QVERIFY(planner.plan(keysym(0), QPointF(), 0, Unlocked).refusal == Refusal::UnmappedKey);
        // A key event of a type that is neither press nor release.
        Wire::Input odd = key(30, true);
        odd.eventType = QEvent::None;
        const Plan oddPlan = planner.plan(odd, QPointF(), 0, Unlocked);
        QVERIFY(oddPlan.events.isEmpty());
        QVERIFY(oddPlan.refusal == Refusal::UnsupportedInput);
    }

    void capsLockIsPostedAsAKeyByDefault()
    {
        InputPlanner planner;
        const Plan down = press(planner, 58);
        QCOMPARE(down.events[0].keyCode, quint16(Key::CapsLock));
        QCOMPARE(down.events[0].flags, quint64(0));
        QCOMPARE(release(planner, 58).events[0].keyCode, quint16(Key::CapsLock));
    }

    void capsLockCanInsteadBeAFlagOnLaterEvents()
    {
        InputPlannerOptions options;
        options.capsLockAsFlag = true;
        InputPlanner planner(options);
        QVERIFY(press(planner, 58).events.isEmpty()); // no key is posted
        QVERIFY(release(planner, 58).events.isEmpty());
        QVERIFY(!planner.holdsAnything());
        QCOMPARE(press(planner, 30).events[0].flags, Flag::AlphaShift);
        release(planner, 30);
        press(planner, 58); // a second press turns it off again
        release(planner, 58);
        QCOMPARE(press(planner, 30).events[0].flags, quint64(0));
        // A key that repeats while Caps Lock is held toggles only once.
        press(planner, 58);
        press(planner, 58);
        release(planner, 58);
        release(planner, 30);
        QCOMPARE(press(planner, 30).events[0].flags, Flag::AlphaShift);
    }

    void asciiTextOnAUsLayoutIsTypedAsKeyTapsWithShiftWhenNeeded()
    {
        InputPlanner planner;
        const Plan lower = planner.plan(keysym('a'), QPointF(), 0, Unlocked);
        QCOMPARE(lower.events.size(), 2);
        QCOMPARE(lower.events[0].keyCode, quint16(Key::ANSI_A));
        QVERIFY(lower.events[0].down);
        QCOMPARE(lower.events[0].flags, quint64(0));
        QCOMPARE(lower.events[0].pauseAfterMs, quint8(20));
        QCOMPARE(lower.events[1].keyCode, quint16(Key::ANSI_A));
        QVERIFY(!lower.events[1].down);
        QCOMPARE(lower.events[1].pauseAfterMs, quint8(10));

        const Plan upper = planner.plan(keysym('A'), QPointF(), 0, Unlocked);
        QCOMPARE(upper.events.size(), 4);
        QCOMPARE(upper.events[0].keyCode, quint16(Key::Shift));
        QVERIFY(upper.events[0].down);
        QCOMPARE(upper.events[0].flags, Flag::Shift);
        QCOMPARE(upper.events[1].keyCode, quint16(Key::ANSI_A));
        QVERIFY(upper.events[1].down);
        QCOMPARE(upper.events[1].flags, Flag::Shift);
        QCOMPARE(upper.events[2].keyCode, quint16(Key::ANSI_A));
        QVERIFY(!upper.events[2].down);
        QCOMPARE(upper.events[2].flags, Flag::Shift);
        QCOMPARE(upper.events[3].keyCode, quint16(Key::Shift));
        QVERIFY(!upper.events[3].down);
        QCOMPARE(upper.events[3].flags, quint64(0));
        QVERIFY(!planner.holdsAnything()); // a tap holds nothing: its release is already in the plan

        const Plan bang = planner.plan(keysym('!'), QPointF(), 0, Unlocked);
        QCOMPARE(bang.events[1].keyCode, quint16(Key::ANSI_1));
        QCOMPARE(bang.events[1].flags, Flag::Shift);
    }

    void controlKeysymsAreKeyTapsOnAnyLayout()
    {
        InputPlanner planner;
        const Plan enter = planner.plan(keysym(0xFF0D), QPointF(), 0, UnlockedOtherLayout);
        QCOMPARE(enter.events.size(), 2);
        QCOMPARE(enter.events[0].keyCode, quint16(Key::Return));
        QCOMPARE(planner.plan(keysym(0xFF08), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::Delete));
        QCOMPARE(planner.plan(keysym(0xFF1B), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::Escape));
        QCOMPARE(planner.plan(keysym(0xFF09), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::Tab));
        QCOMPARE(planner.plan(keysym(0xFFFF), QPointF(), 0, Unlocked).events[0].keyCode, quint16(Key::ForwardDelete));
    }

    void textThatHasNoUsKeyIsPostedAsAUnicodeStringWhenUnlocked()
    {
        InputPlanner planner;
        const Plan accent = planner.plan(keysym(0xE9), QPointF(), 0, Unlocked); // e with acute
        QCOMPARE(accent.events.size(), 1);
        QVERIFY(accent.events[0].kind == PlannedEvent::Kind::Text);
        QCOMPARE(accent.events[0].text, QString::fromUcs4(U"é"));
        const Plan euro = planner.plan(keysym(0x010020AC), QPointF(), 0, Unlocked);
        QCOMPARE(euro.events[0].text, QString::fromUcs4(U"€"));
        const Plan beyondBmp = planner.plan(keysym(0x0101F600), QPointF(), 0, Unlocked);
        QCOMPARE(beyondBmp.events[0].text.size(), 2); // a surrogate pair is one character
        // On a layout that is not U.S., even ASCII is typed as the character, not as a U.S. key.
        const Plan other = planner.plan(keysym('a'), QPointF(), 0, UnlockedOtherLayout);
        QVERIFY(other.events[0].kind == PlannedEvent::Kind::Text);
        QCOMPARE(other.events[0].text, QStringLiteral("a"));
    }

    void aTextReleaseAndAnUnknownKeysymCarryNothing()
    {
        InputPlanner planner;
        const Plan up = planner.plan(keysym('a', false), QPointF(), 0, Unlocked);
        QVERIFY(up.events.isEmpty());
        QVERIFY(up.refusal == Refusal::None);
        const Plan function = planner.plan(keysym(0xFF51), QPointF(), 0, Unlocked); // Left keysym: not text
        QVERIFY(function.events.isEmpty());
        QVERIFY(function.refusal == Refusal::UnmappedKey);
    }

    void lockedScreenOnANonUsLayoutRefusesPressesButNotReleases()
    {
        InputPlanner planner;
        press(planner, 30, Unlocked); // held before the lock screen came up
        press(planner, 125, Unlocked);
        const Plan refused = press(planner, 31, LockedOther);
        QVERIFY(refused.events.isEmpty());
        QVERIFY(refused.refusal == Refusal::LockedNonUsLayout);
        QVERIFY(planner.plan(keysym('a'), QPointF(), 0, LockedOther).refusal == Refusal::LockedNonUsLayout);
        QVERIFY(planner.plan(keysym(0xFF0D), QPointF(), 0, LockedOther).refusal == Refusal::LockedNonUsLayout);
        // The key that is already down is still released, and so is the modifier.
        QCOMPARE(release(planner, 30, LockedOther).events.size(), 1);
        QCOMPARE(release(planner, 125, LockedOther).events.size(), 1);
        // The refused key left nothing behind, and its release is silent.
        QVERIFY(!planner.holdsAnything());
        QVERIFY(release(planner, 31, LockedOther).events.isEmpty());
        // A repeat of a key that is already down is not a new press: it goes through.
        press(planner, 30, Unlocked);
        QCOMPARE(press(planner, 30, LockedOther).events.size(), 1);
    }

    void lockedScreenOnAUsLayoutTypesAsciiAndRefusesUnicode()
    {
        InputPlanner planner;
        QCOMPARE(press(planner, 30, LockedUs).events.size(), 1);
        release(planner, 30, LockedUs);
        QCOMPARE(planner.plan(keysym('Q'), QPointF(), 0, LockedUs).events.size(), 4);
        const Plan unicode = planner.plan(keysym(0xE9), QPointF(), 0, LockedUs);
        QVERIFY(unicode.events.isEmpty());
        QVERIFY(unicode.refusal == Refusal::LockedUnicodeText);
        QCOMPARE(planner.plan(keysym(0xFF0D), QPointF(), 0, LockedUs).events.size(), 2); // Return
    }

    void releaseAllReleasesKeysNewestFirstWithShrinkingFlags()
    {
        InputPlanner planner;
        press(planner, 29); // Ctrl
        press(planner, 42); // Shift
        press(planner, 30); // A
        const QList<PlannedEvent> released = planner.releaseAll();
        QCOMPARE(released.size(), 3);
        QCOMPARE(released[0].keyCode, quint16(Key::ANSI_A));
        QCOMPARE(released[0].flags, Flag::Control | Flag::Shift);
        QCOMPARE(released[1].keyCode, quint16(Key::Shift));
        QCOMPARE(released[1].flags, Flag::Control);
        QCOMPARE(released[2].keyCode, quint16(Key::Control));
        QCOMPARE(released[2].flags, quint64(0));
        for (const PlannedEvent &event : released) QVERIFY(!event.down);
        QVERIFY(!planner.holdsAnything());
        QVERIFY(planner.releaseAll().isEmpty()); // idempotent
        // After a release the same key can be pressed again as a fresh press, not as a repeat.
        QVERIFY(!press(planner, 30).events[0].autorepeat);
    }

    void lockKeysMenuAndJisKeysAreTypedAsTheirStandIns()
    {
        InputPlanner planner;
        const struct {
            quint32 evdev;
            quint16 code;
        } rows[] = {{69, Key::ANSI_KeypadClear}, {70, Key::F14}, {99, Key::F13}, {119, Key::F15}, {139, Key::ContextualMenu},
                    {89, Key::JIS_Underscore}, {90, Key::JIS_Kana}, {121, Key::JIS_KeypadComma}};
        for (const auto &row : rows) {
            const Plan down = press(planner, row.evdev);
            QVERIFY(down.refusal == Refusal::None);
            QCOMPARE(down.events.size(), 1);
            QVERIFY(down.events[0].kind == PlannedEvent::Kind::Key);
            QCOMPARE(down.events[0].keyCode, row.code);
            QCOMPARE(down.events[0].flags, quint64(0));
            QCOMPARE(release(planner, row.evdev).events[0].keyCode, row.code);
        }
        QVERIFY(!planner.holdsAnything());
    }

    void mediaKeysArePostedAsSystemKeysAndARepeatIsAFreshPress()
    {
        InputPlanner planner;
        const Plan down = press(planner, 114); // volume down
        QCOMPARE(down.events.size(), 1);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::MediaKey);
        QCOMPARE(down.events[0].mediaKey, Media::SoundDown);
        QVERIFY(down.events[0].down);
        QVERIFY(planner.holdsAnything());
        const Plan repeat = press(planner, 114); // the client repeats the held key
        QCOMPARE(repeat.events.size(), 1);
        QVERIFY(repeat.events[0].kind == PlannedEvent::Kind::MediaKey);
        QVERIFY(repeat.events[0].down);
        QVERIFY(!repeat.events[0].autorepeat);
        const Plan up = release(planner, 114);
        QCOMPARE(up.events.size(), 1);
        QVERIFY(up.events[0].kind == PlannedEvent::Kind::MediaKey);
        QCOMPARE(up.events[0].mediaKey, Media::SoundDown);
        QVERIFY(!up.events[0].down);
        QVERIFY(!planner.holdsAnything());
        QCOMPARE(press(planner, 113).events[0].mediaKey, Media::Mute);
        QCOMPARE(press(planner, 164).events[0].mediaKey, Media::Play);
    }

    void mediaKeysIgnoreTheNonUsLockRefusalButTypingKeysDoNot()
    {
        InputPlanner planner;
        QCOMPARE(press(planner, 115, LockedOther).events.size(), 1); // volume up (Ruling R20)
        QVERIFY(press(planner, 30, LockedOther).refusal == Refusal::LockedNonUsLayout);
        QCOMPARE(release(planner, 115, LockedOther).events.size(), 1);
    }

    void releaseAllReleasesAHeldMediaKeyAsASystemKey()
    {
        InputPlanner planner;
        press(planner, 29); // Control
        press(planner, 164); // play/pause
        const QList<PlannedEvent> released = planner.releaseAll();
        QCOMPARE(released.size(), 2);
        QVERIFY(released[0].kind == PlannedEvent::Kind::MediaKey);
        QCOMPARE(released[0].mediaKey, Media::Play);
        QVERIFY(!released[0].down);
        QCOMPARE(released[0].flags, Flag::Control);
        QCOMPARE(released[1].keyCode, quint16(Key::Control));
        QVERIFY(!planner.holdsAnything());
    }

    void relativePointerInputIsRefused()
    {
        InputPlanner planner;
        Wire::Input input;
        input.type = Wire::Input::Type::RelativePointer;
        input.eventType = QEvent::MouseMove;
        const Plan plan = planner.plan(input, QPointF(1, 1), 0, Unlocked);
        QVERIFY(plan.events.isEmpty());
        QVERIFY(plan.refusal == Refusal::UnsupportedInput);
    }
};

QTEST_GUILESS_MAIN(MacInputPlannerTest)
#include "MacInputPlannerTest.moc"
