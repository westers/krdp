// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QList>
#include <optional>
#include <QPointF>
#include <QString>

#include "ConsoleWorkerWire.h"
#include "MacKeymap.h"

namespace KRdp
{
/** One thing to post to the Mac. Plain data: the planner makes them, the poster (CGEvent, or a recorder in tests) posts them. */
struct PlannedEvent {
    enum class Kind : quint8 {
        Key, ///< a key down or up (keyCode, down, autorepeat)
        Text, ///< one character as a Unicode string, posted as a down and an up
        MouseMove, ///< pointer moved with no button held
        MouseDrag, ///< pointer moved with `button` held
        MouseButton, ///< `button` goes down or up
        Scroll, ///< pixels
        MediaKey, ///< a system key (volume, play, ...): an NX system-defined event, with mediaKey and down (Ruling R15)
    };
    Kind kind = Kind::Key;
    quint64 flags = 0; ///< CGEventFlags to set: the modifiers held after this event
    quint16 keyCode = 0; ///< Key: macOS virtual key code
    bool down = false; ///< Key and MouseButton
    bool autorepeat = false; ///< Key: the client repeats a key that is already down
    quint8 pauseAfterMs = 0; ///< the poster waits this long after posting (typed-character taps)
    QString text; ///< Text
    QPointF point; ///< pointer events: global points
    QPointF delta; ///< MouseMove/MouseDrag: movement since the previous pointer event
    quint8 button = 0; ///< MouseDrag/MouseButton: 0 left, 1 right, 2 middle, 3 back, 4 forward
    int clickState = 1; ///< MouseButton: 1 single, 2 double, 3 triple click
    qint32 scrollX = 0; ///< Scroll: pixels, CGEvent sign
    qint32 scrollY = 0; ///< Scroll: pixels, CGEvent sign (positive scrolls the content down)
    quint8 mediaKey = 0; ///< MediaKey: NX_KEYTYPE_* (MacKeymap::Media)
    bool operator==(const PlannedEvent &) const = default;
};

/** What the Mac is doing right now, read by the sink for every key event. */
struct InputContext {
    bool locked = false; ///< the lock screen is up
    bool usLayout = true; ///< the current keyboard layout is U.S. or ABC
};

/** Why an input produced no event (the sink logs it, never with the input itself). */
enum class Refusal : quint8 {
    None,
    UnsupportedInput, ///< relative pointer, an unknown event type, a button the Mac has no number for, a position that is not a number
    UnmappedKey, ///< a key the table has no Mac key for, or a keysym that is no character
    LockedNonUsLayout, ///< a key press while the Mac is locked and the layout is not U.S. (Decision D4 of plan 2b)
    LockedUnicodeText, ///< text with no U.S. key while the Mac is locked
};

struct Plan {
    QList<PlannedEvent> events;
    Refusal refusal = Refusal::None;
};

struct InputPlannerOptions {
    bool capsLockAsFlag = false; ///< Ruling R5: false posts Caps Lock as a key
    qint64 doubleClickMs = 500; ///< Ruling R7
    double doubleClickDistance = 4.0; ///< points
    double pixelsPerNotch = 40.0; ///< Ruling R8: pixels scrolled for one 120-unit wheel notch
};

/**
 * Turns the client's input into events for the Mac and remembers what is held, so a release can always be made up.
 * Pure: no Apple header, no clock of its own, no log. Not thread safe (the worker uses it on its main thread).
 */
class InputPlanner
{
public:
    InputPlanner();
    explicit InputPlanner(const InputPlannerOptions &options);

    /**
     * \a position is where a Mouse or Wheel input is, in the screen's global points (MacWorker::inject computed it); keys ignore it.
     * \a nowMs is a monotonic millisecond clock (click counting); \a context is read by the caller once per key event.
     */
    Plan plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context);

    /** Everything still held, released: keys newest first with the modifier flags shrinking. Forgets it all: click history, scroll remainders and the pointer position too. */
    QList<PlannedEvent> releaseAll();
    bool holdsAnything() const;

private:
    struct HeldKey {
        quint32 evdev;
        quint16 code;
        quint64 modifier;
        quint8 media; ///< MacKeymap::Media::None for an ordinary key
    };

    Plan planKey(const ConsoleWorkerWire::Input &input, const InputContext &context);
    Plan planText(const ConsoleWorkerWire::Input &input, const InputContext &context);
    Plan planMouse(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs);
    Plan planWheel(const ConsoleWorkerWire::Input &input, const QPointF &position);
    PlannedEvent pointerMove(const QPointF &position);
    int nextClickState(quint8 button, const QPointF &position, qint64 nowMs);
    QList<PlannedEvent> tap(const MacKeymap::UsCharacter &character) const;
    quint64 heldFlags() const;
    PlannedEvent eventFor(const HeldKey &key, bool down) const; ///< the event of a held key (ordinary or system key), flags as held right now

    InputPlannerOptions m_options;
    QList<HeldKey> m_keys; ///< in press order
    bool m_capsOn = false; ///< capsLockAsFlag: the flag state
    bool m_capsDown = false; ///< capsLockAsFlag: the key is down (a repeat must not toggle again)
    struct HeldButton {
        quint8 button;
        int clickState;
    };
    QList<HeldButton> m_buttons; ///< in press order
    QPointF m_position; ///< the last pointer position posted
    bool m_positionKnown = false;
    qint64 m_lastClickMs = 0;
    QPointF m_lastClickPoint;
    quint8 m_lastClickButton = 0;
    int m_lastClickCount = 0; ///< 0: no click yet
    double m_scrollRemainderX = 0; ///< pixels not yet posted
    double m_scrollRemainderY = 0;
};
}
