// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>
#include <climits>
#include <limits>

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

Wire::Input mouse(QEvent::Type type, Qt::MouseButton button = Qt::NoButton)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Mouse;
    input.eventType = type;
    input.button = button;
    return input;
}

Wire::Input wheel(int x, int y)
{
    Wire::Input input;
    input.type = Wire::Input::Type::Wheel;
    input.eventType = QEvent::Wheel;
    input.angleDelta = QPoint(x, y);
    return input;
}

Plan move(InputPlanner &planner, double x, double y, qint64 now = 0)
{
    return planner.plan(mouse(QEvent::MouseMove), QPointF(x, y), now, Unlocked);
}
Plan buttonDown(InputPlanner &planner, Qt::MouseButton button, double x, double y, qint64 now = 0)
{
    return planner.plan(mouse(QEvent::MouseButtonPress, button), QPointF(x, y), now, Unlocked);
}
Plan buttonUp(InputPlanner &planner, Qt::MouseButton button, double x, double y, qint64 now = 0)
{
    return planner.plan(mouse(QEvent::MouseButtonRelease, button), QPointF(x, y), now, Unlocked);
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

    void aMoveWithNoButtonIsAMouseMoveWithItsDelta()
    {
        InputPlanner planner;
        const Plan first = move(planner, 100, 50);
        QCOMPARE(first.events.size(), 1);
        QVERIFY(first.events[0].kind == PlannedEvent::Kind::MouseMove);
        QCOMPARE(first.events[0].point, QPointF(100, 50));
        QCOMPARE(first.events[0].delta, QPointF(0, 0)); // nothing to measure against yet
        const Plan second = move(planner, 103, 48);
        QCOMPARE(second.events[0].delta, QPointF(3, -2));
        QVERIFY(second.refusal == Refusal::None);
    }

    void aPressAtANewPlaceMovesThereFirstAndAMoveWithTheButtonHeldIsADrag()
    {
        InputPlanner planner;
        const Plan down = buttonDown(planner, Qt::LeftButton, 10, 10);
        QCOMPARE(down.events.size(), 2);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::MouseMove); // the pointer is not there yet
        QCOMPARE(down.events[0].point, QPointF(10, 10));
        QVERIFY(down.events[1].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(down.events[1].down);
        QCOMPARE(down.events[1].button, quint8(0));
        QCOMPARE(down.events[1].clickState, 1);
        QCOMPARE(down.events[1].point, QPointF(10, 10));
        const Plan drag = move(planner, 20, 30);
        QVERIFY(drag.events[0].kind == PlannedEvent::Kind::MouseDrag);
        QCOMPARE(drag.events[0].button, quint8(0));
        QCOMPARE(drag.events[0].delta, QPointF(10, 20));
        // The release is at the last position: no extra move.
        const Plan up = buttonUp(planner, Qt::LeftButton, 20, 30);
        QCOMPARE(up.events.size(), 1);
        QVERIFY(up.events[0].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(!up.events[0].down);
        // Afterwards moves are plain moves again.
        QVERIFY(move(planner, 21, 31).events[0].kind == PlannedEvent::Kind::MouseMove);
        // A press where the pointer already is needs no move.
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 21, 31).events.size(), 1);
    }

    void aReleaseAwayFromTheLastMoveDragsThereFirst()
    {
        InputPlanner planner;
        buttonDown(planner, Qt::LeftButton, 10, 10);
        const Plan up = buttonUp(planner, Qt::LeftButton, 40, 40);
        QCOMPARE(up.events.size(), 2);
        QVERIFY(up.events[0].kind == PlannedEvent::Kind::MouseDrag);
        QCOMPARE(up.events[0].point, QPointF(40, 40));
        QVERIFY(up.events[1].kind == PlannedEvent::Kind::MouseButton);
        QVERIFY(!up.events[1].down);
    }

    void everyButtonTheMacKnowsHasItsNumber()
    {
        InputPlanner planner;
        const struct {
            Qt::MouseButton qt;
            quint8 number;
        } rows[] = {{Qt::LeftButton, 0}, {Qt::RightButton, 1}, {Qt::MiddleButton, 2}, {Qt::BackButton, 3}, {Qt::ForwardButton, 4}};
        for (const auto &row : rows) {
            const Plan down = buttonDown(planner, row.qt, 5, 5);
            QCOMPARE(down.events.last().button, row.number);
            QVERIFY(buttonUp(planner, row.qt, 5, 5).events.last().button == row.number);
        }
        const Plan other = buttonDown(planner, Qt::ExtraButton5, 5, 5);
        QVERIFY(other.events.isEmpty());
        QVERIFY(other.refusal == Refusal::UnsupportedInput);
        QVERIFY(buttonDown(planner, Qt::NoButton, 5, 5).refusal == Refusal::UnsupportedInput);
        // Moving with a right button held drags the right button.
        buttonDown(planner, Qt::RightButton, 5, 5);
        QCOMPARE(move(planner, 9, 9).events[0].button, quint8(1));
    }

    void clicksInARowCountUpToThreeThenStartOver()
    {
        InputPlanner planner;
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 100, 0).events.last().clickState, 1);
        buttonUp(planner, Qt::LeftButton, 100, 100, 50);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 101, 100, 300).events.last().clickState, 2); // within 500 ms and 4 points
        buttonUp(planner, Qt::LeftButton, 101, 100, 350);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 101, 550).events.last().clickState, 3);
        buttonUp(planner, Qt::LeftButton, 100, 101, 600);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 100, 800).events.last().clickState, 1); // a fourth click starts over
        buttonUp(planner, Qt::LeftButton, 100, 100, 850);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 100, 100, 1400).events.last().clickState, 1); // 600 ms later: too slow
        buttonUp(planner, Qt::LeftButton, 100, 100, 1450);
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 140, 100, 1500).events.last().clickState, 1); // too far
        buttonUp(planner, Qt::LeftButton, 140, 100, 1550);
        QCOMPARE(buttonDown(planner, Qt::RightButton, 140, 100, 1600).events.last().clickState, 1); // another button
    }

    void theReleaseKeepsTheClickStateOfItsPress()
    {
        InputPlanner planner;
        buttonDown(planner, Qt::LeftButton, 100, 100, 0);
        buttonUp(planner, Qt::LeftButton, 100, 100, 10);
        buttonDown(planner, Qt::LeftButton, 100, 100, 100);
        QCOMPARE(buttonUp(planner, Qt::LeftButton, 100, 100, 110).events.last().clickState, 2);
    }

    void aDuplicatePressAndAStrayReleaseAreSilent()
    {
        InputPlanner planner;
        const Plan stray = buttonUp(planner, Qt::LeftButton, 5, 5);
        QVERIFY(stray.events.isEmpty());
        QVERIFY(stray.refusal == Refusal::None);
        buttonDown(planner, Qt::LeftButton, 5, 5);
        const Plan duplicate = buttonDown(planner, Qt::LeftButton, 5, 5);
        QVERIFY(duplicate.events.isEmpty());
        QVERIFY(duplicate.refusal == Refusal::None);
        QCOMPARE(buttonUp(planner, Qt::LeftButton, 5, 5).events.size(), 1);
        QVERIFY(!planner.holdsAnything());
    }

    void pointerEventsCarryTheModifiersThatAreHeld()
    {
        InputPlanner planner;
        press(planner, 125); // Windows key: Command
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 5, 5).events.last().flags, Flag::Command);
        QCOMPARE(move(planner, 6, 6).events[0].flags, Flag::Command);
        QCOMPARE(buttonUp(planner, Qt::LeftButton, 6, 6).events.last().flags, Flag::Command);
        release(planner, 125);
        QCOMPARE(move(planner, 7, 7).events[0].flags, quint64(0));
    }

    void wheelPixelsAreScaledAndTheSignIsFlippedForTheMac()
    {
        InputPlanner planner;
        const Plan down = planner.plan(wheel(0, 120), QPointF(50, 60), 0, Unlocked); // the client scrolled down one notch
        QCOMPARE(down.events.size(), 1);
        QVERIFY(down.events[0].kind == PlannedEvent::Kind::Scroll);
        QCOMPARE(down.events[0].scrollY, -40); // CGEvent: negative scrolls the content up, which is what scrolling down does
        QCOMPARE(down.events[0].scrollX, 0);
        QCOMPARE(down.events[0].point, QPointF(50, 60));
        QCOMPARE(planner.plan(wheel(0, -240), QPointF(), 0, Unlocked).events[0].scrollY, 80);
        QCOMPARE(planner.plan(wheel(120, 0), QPointF(), 0, Unlocked).events[0].scrollX, -40); // right
        QCOMPARE(planner.plan(wheel(-120, 0), QPointF(), 0, Unlocked).events[0].scrollX, 40);
        const Plan both = planner.plan(wheel(120, 120), QPointF(), 0, Unlocked);
        QCOMPARE(both.events[0].scrollX, -40);
        QCOMPARE(both.events[0].scrollY, -40);
    }

    void smallWheelStepsAccumulateInsteadOfBeingLost()
    {
        InputPlannerOptions options;
        options.pixelsPerNotch = 60.0; // one wire unit is exactly half a pixel
        InputPlanner planner(options);
        QVERIFY(planner.plan(wheel(0, 1), QPointF(), 0, Unlocked).events.isEmpty());
        const Plan second = planner.plan(wheel(0, 1), QPointF(), 0, Unlocked);
        QCOMPARE(second.events.size(), 1);
        QCOMPARE(second.events[0].scrollY, -1);
        QVERIFY(planner.plan(wheel(0, 1), QPointF(), 0, Unlocked).events.isEmpty()); // the remainder starts again at half
    }

    void wheelEventsCarryHeldModifiers()
    {
        InputPlanner planner;
        press(planner, 29); // Ctrl: zoom in many apps
        QCOMPARE(planner.plan(wheel(0, 120), QPointF(), 0, Unlocked).events[0].flags, Flag::Control);
    }

    void nonsenseWheelIsClampedAndANonFinitePositionIsRefused()
    {
        InputPlanner planner;
        const Plan huge = planner.plan(wheel(INT_MIN, INT_MAX), QPointF(), 0, Unlocked);
        QCOMPARE(huge.events[0].scrollY, -800); // at most 20 notches of 40 pixels in one record
        QCOMPARE(huge.events[0].scrollX, 800);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        for (const QPointF &where : {QPointF(nan, 1), QPointF(1, inf), QPointF(-inf, nan)}) {
            const Plan plan = planner.plan(mouse(QEvent::MouseMove), where, 0, Unlocked);
            QVERIFY(plan.events.isEmpty());
            QVERIFY(plan.refusal == Refusal::UnsupportedInput);
        }
        // Nothing was remembered from the refused ones: the next move has no delta.
        QCOMPARE(move(planner, 5, 5).events[0].delta, QPointF(0, 0));
        // A mouse input with an event type that is none of move, press or release.
        QVERIFY(planner.plan(mouse(QEvent::MouseButtonDblClick, Qt::LeftButton), QPointF(1, 1), 0, Unlocked).refusal == Refusal::UnsupportedInput);
        Wire::Input notAWheel = wheel(0, 120);
        notAWheel.eventType = QEvent::MouseMove;
        QVERIFY(planner.plan(notAWheel, QPointF(), 0, Unlocked).refusal == Refusal::UnsupportedInput);
    }

    void releaseAllReleasesButtonsBeforeKeys()
    {
        InputPlanner planner;
        press(planner, 125); // Command
        buttonDown(planner, Qt::LeftButton, 30, 40);
        buttonDown(planner, Qt::RightButton, 30, 40);
        QVERIFY(planner.holdsAnything());
        const QList<PlannedEvent> released = planner.releaseAll();
        QCOMPARE(released.size(), 3);
        QVERIFY(released[0].kind == PlannedEvent::Kind::MouseButton); // newest button first
        QCOMPARE(released[0].button, quint8(1));
        QCOMPARE(released[0].flags, Flag::Command); // still modified: the key is released after the buttons
        QCOMPARE(released[0].point, QPointF(30, 40));
        QVERIFY(!released[0].down);
        QCOMPARE(released[1].button, quint8(0));
        QVERIFY(released[2].kind == PlannedEvent::Kind::Key);
        QCOMPARE(released[2].keyCode, quint16(Key::Command));
        QVERIFY(!planner.holdsAnything());
        QVERIFY(planner.releaseAll().isEmpty());
        // A new press after the release is a fresh press.
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 30, 40, 5000).events.last().clickState, 1);
    }

    void releaseAllForgetsClickHistoryScrollRemainderAndPosition()
    {
        InputPlannerOptions options;
        options.pixelsPerNotch = 60.0;
        InputPlanner planner(options);
        buttonDown(planner, Qt::LeftButton, 30, 40, 0);
        buttonUp(planner, Qt::LeftButton, 30, 40, 10);
        buttonDown(planner, Qt::LeftButton, 30, 40, 50); // count 2, still held
        QVERIFY(planner.plan(wheel(0, 1), QPointF(), 0, Unlocked).events.isEmpty()); // half a pixel pending
        planner.releaseAll();
        // 100 ms after the last click, same place: inside the multi-click window, yet a fresh start.
        QCOMPARE(buttonDown(planner, Qt::LeftButton, 30, 40, 100).events.last().clickState, 1);
        // The pending half pixel is gone: one more unit is again only half a pixel.
        QVERIFY(planner.plan(wheel(0, 1), QPointF(), 0, Unlocked).events.isEmpty());
        // The pointer position is unknown again: no delta.
        planner.releaseAll();
        QCOMPARE(move(planner, 5, 5).events[0].delta, QPointF(0, 0));
    }

    void aRefusedWheelPositionIsRefusedLikeAMouseOne()
    {
        InputPlanner planner;
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        for (const QPointF &where : {QPointF(nan, 1), QPointF(1, inf)}) {
            const Plan plan = planner.plan(wheel(0, 120), where, 0, Unlocked);
            QVERIFY(plan.events.isEmpty());
            QVERIFY(plan.refusal == Refusal::UnsupportedInput);
        }
        QCOMPARE(planner.plan(wheel(0, 120), QPointF(1, 1), 0, Unlocked).events[0].scrollY, -40); // no remainder was kept
    }

    void capsLockAsFlagOnALockedNonUsLayoutIsRefusedAndLeavesNoState()
    {
        InputPlannerOptions options;
        options.capsLockAsFlag = true;
        InputPlanner planner(options);
        const Plan refused = press(planner, 58, LockedOther);
        QVERIFY(refused.events.isEmpty());
        QVERIFY(refused.refusal == Refusal::LockedNonUsLayout);
        release(planner, 58, LockedOther);
        QCOMPARE(press(planner, 30, Unlocked).events[0].flags, quint64(0)); // caps state unchanged
        release(planner, 30);
        press(planner, 58); // unlocked: toggles on as before
        release(planner, 58);
        QCOMPARE(press(planner, 30, Unlocked).events[0].flags, Flag::AlphaShift);
    }
};

QTEST_GUILESS_MAIN(MacInputPlannerTest)
#include "MacInputPlannerTest.moc"
