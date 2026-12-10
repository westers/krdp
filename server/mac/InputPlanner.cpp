// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "InputPlanner.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "EvdevCodes.h"

namespace KRdp
{
namespace
{
using Type = ConsoleWorkerWire::Input::Type;

// Typed characters are posted with the pauses that worked at the lock screen in the spike (Ruling R11).
constexpr quint8 TapDownPauseMs = 20;
constexpr quint8 TapPauseMs = 10;

Plan planOf(QList<PlannedEvent> events)
{
    Plan plan;
    plan.events = std::move(events);
    return plan;
}

Plan refuse(Refusal refusal)
{
    Plan plan;
    plan.refusal = refusal;
    return plan;
}

PlannedEvent keyEvent(quint16 code, bool down, quint64 flags, quint8 pauseAfterMs = 0)
{
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Key;
    event.keyCode = code;
    event.down = down;
    event.flags = flags;
    event.pauseAfterMs = pauseAfterMs;
    return event;
}

constexpr int MaxWheelUnits = 2400; // 20 notches in one record: more is a broken or hostile client

/** The Mac's number for a pointer button: 0 left, 1 right, 2 middle, 3 back, 4 forward. */
std::optional<quint8> macButton(Qt::MouseButton button)
{
    switch (button) {
    case Qt::LeftButton: return 0;
    case Qt::RightButton: return 1;
    case Qt::MiddleButton: return 2;
    case Qt::BackButton: return 3;
    case Qt::ForwardButton: return 4;
    default: return std::nullopt;
    }
}
}

InputPlanner::InputPlanner() = default;

InputPlanner::InputPlanner(const InputPlannerOptions &options)
    : m_options(options)
{
}

Plan InputPlanner::plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context)
{
    switch (input.type) {
    case Type::Key:
        return input.nativeScanCode != 0 ? planKey(input, context) : planText(input, context);
    case Type::Mouse:
        return planMouse(input, position, nowMs);
    case Type::Wheel:
        return planWheel(input, position);
    case Type::RelativePointer:
        break; // the Mac does not advertise relative pointer input (Ruling R3)
    }
    return refuse(Refusal::UnsupportedInput);
}

quint64 InputPlanner::heldFlags() const
{
    quint64 flags = m_capsOn ? MacKeymap::Flag::AlphaShift : 0;
    for (const HeldKey &held : m_keys) flags |= held.modifier;
    return flags;
}

Plan InputPlanner::planKey(const ConsoleWorkerWire::Input &input, const InputContext &context)
{
    if (input.eventType != QEvent::KeyPress && input.eventType != QEvent::KeyRelease) return refuse(Refusal::UnsupportedInput);
    const bool down = input.eventType == QEvent::KeyPress;
    const quint32 evdev = input.nativeScanCode;
    const auto held = std::find_if(m_keys.begin(), m_keys.end(), [evdev](const HeldKey &key) { return key.evdev == evdev; });

    if (evdev == Evdev::KeyCapsLock && m_options.capsLockAsFlag) {
        if (down && context.locked && !context.usLayout) return refuse(Refusal::LockedNonUsLayout); // D4: a refused press leaves no state behind
        if (down && !m_capsDown) m_capsOn = !m_capsOn;
        m_capsDown = down;
        return {};
    }
    if (!down) {
        if (held == m_keys.end()) return {}; // a release of a key this planner never pressed (refused, or pressed before control began)
        const HeldKey gone = *held;
        m_keys.erase(held);
        return planOf({eventFor(gone, false)}); // flags after the removal: a released modifier has already dropped its bit
    }
    const auto mapped = MacKeymap::forEvdev(evdev);
    if (!mapped) return refuse(Refusal::UnmappedKey);
    if (held != m_keys.end()) { // the client repeats a key it holds
        if (mapped->modifier != 0) return {}; // a held modifier repeating changes nothing
        PlannedEvent repeat = eventFor(*held, true);
        repeat.autorepeat = !mapped->isMedia(); // a held volume key is a fresh press each time (Ruling R15)
        return planOf({repeat});
    }
    if (context.locked && !context.usLayout && !mapped->isMedia()) return refuse(Refusal::LockedNonUsLayout); // R20: media keys are not typing
    m_keys.append({evdev, mapped->code, mapped->modifier, mapped->media});
    return planOf({eventFor(m_keys.last(), true)}); // heldFlags() already includes this key's own modifier bit
}

PlannedEvent InputPlanner::eventFor(const HeldKey &key, bool down) const
{
    if (key.media == MacKeymap::Media::None) return keyEvent(key.code, down, heldFlags());
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::MediaKey;
    event.mediaKey = key.media;
    event.down = down;
    event.flags = heldFlags();
    return event;
}

QList<PlannedEvent> InputPlanner::tap(const MacKeymap::UsCharacter &character) const
{
    const quint64 base = heldFlags();
    const quint64 flags = character.shift ? (base | MacKeymap::Flag::Shift) : base;
    QList<PlannedEvent> events;
    if (character.shift) events.append(keyEvent(MacKeymap::Key::Shift, true, flags, TapPauseMs));
    events.append(keyEvent(character.code, true, flags, TapDownPauseMs));
    events.append(keyEvent(character.code, false, flags, TapPauseMs));
    if (character.shift) events.append(keyEvent(MacKeymap::Key::Shift, false, base));
    return events;
}

Plan InputPlanner::planText(const ConsoleWorkerWire::Input &input, const InputContext &context)
{
    if (input.eventType == QEvent::KeyRelease) return {}; // text is a tap: its press already carried everything
    if (input.eventType != QEvent::KeyPress) return refuse(Refusal::UnsupportedInput);
    const quint32 symbol = input.nativeVirtualKey;
    if (const auto control = MacKeymap::keyForControlKeysym(symbol)) {
        if (context.locked && !context.usLayout) return refuse(Refusal::LockedNonUsLayout);
        return planOf(tap({control->code, false}));
    }
    const auto character = MacKeymap::characterForKeysym(symbol);
    if (!character) return refuse(Refusal::UnmappedKey);
    if (context.locked && !context.usLayout) return refuse(Refusal::LockedNonUsLayout);
    if (context.usLayout) {
        if (const auto usKey = MacKeymap::usKeyForCharacter(*character)) return planOf(tap(*usKey)); // Ruling R4
    }
    if (context.locked) return refuse(Refusal::LockedUnicodeText); // a Unicode string into the secure field is unproven
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Text;
    event.down = true;
    event.flags = heldFlags();
    event.text = QString::fromUcs4(&*character, 1);
    return planOf({event});
}

PlannedEvent InputPlanner::pointerMove(const QPointF &position)
{
    PlannedEvent event;
    event.flags = heldFlags();
    event.point = position;
    event.delta = m_positionKnown ? position - m_position : QPointF();
    if (m_buttons.isEmpty()) {
        event.kind = PlannedEvent::Kind::MouseMove;
    } else {
        event.kind = PlannedEvent::Kind::MouseDrag;
        event.button = m_buttons.last().button;
    }
    m_position = position;
    m_positionKnown = true;
    return event;
}

int InputPlanner::nextClickState(quint8 button, const QPointF &position, qint64 nowMs)
{
    const QPointF away = position - m_lastClickPoint;
    const bool again = m_lastClickCount > 0 && button == m_lastClickButton && nowMs - m_lastClickMs <= m_options.doubleClickMs
        && std::hypot(away.x(), away.y()) <= m_options.doubleClickDistance;
    const int count = again ? m_lastClickCount % 3 + 1 : 1; // 1, 2, 3, then 1 again
    m_lastClickButton = button;
    m_lastClickPoint = position;
    m_lastClickMs = nowMs;
    m_lastClickCount = count;
    return count;
}

Plan InputPlanner::planMouse(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs)
{
    if (!std::isfinite(position.x()) || !std::isfinite(position.y())) return refuse(Refusal::UnsupportedInput);
    if (input.eventType == QEvent::MouseMove) return planOf({pointerMove(position)});
    if (input.eventType != QEvent::MouseButtonPress && input.eventType != QEvent::MouseButtonRelease) return refuse(Refusal::UnsupportedInput);
    const auto button = macButton(input.button);
    if (!button) return refuse(Refusal::UnsupportedInput);
    const bool down = input.eventType == QEvent::MouseButtonPress;
    const auto held = std::find_if(m_buttons.begin(), m_buttons.end(), [&](const HeldButton &candidate) { return candidate.button == *button; });
    if (down == (held != m_buttons.end())) return {}; // a press of a button that is down, or a release of one that is not

    QList<PlannedEvent> events;
    if (!m_positionKnown || position != m_position) events.append(pointerMove(position)); // a drag while the button is still held at a release
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::MouseButton;
    event.flags = heldFlags();
    event.point = position;
    event.button = *button;
    event.down = down;
    if (down) {
        event.clickState = nextClickState(*button, position, nowMs);
        m_buttons.append({*button, event.clickState});
    } else {
        event.clickState = held->clickState;
        m_buttons.erase(held);
    }
    events.append(event);
    return planOf(events);
}

Plan InputPlanner::planWheel(const ConsoleWorkerWire::Input &input, const QPointF &position)
{
    if (input.eventType != QEvent::Wheel) return refuse(Refusal::UnsupportedInput);
    if (!std::isfinite(position.x()) || !std::isfinite(position.y())) return refuse(Refusal::UnsupportedInput);
    // The wire says positive y is down and positive x is right; CGEvent says the opposite for both (Ruling R8).
    // Multiply before dividing: 120 units are exactly pixelsPerNotch pixels, with no rounding error from 1/3.
    m_scrollRemainderX -= double(qBound(-MaxWheelUnits, input.angleDelta.x(), MaxWheelUnits)) * m_options.pixelsPerNotch / 120.0;
    m_scrollRemainderY -= double(qBound(-MaxWheelUnits, input.angleDelta.y(), MaxWheelUnits)) * m_options.pixelsPerNotch / 120.0;
    const int x = int(std::trunc(m_scrollRemainderX));
    const int y = int(std::trunc(m_scrollRemainderY));
    m_scrollRemainderX -= x;
    m_scrollRemainderY -= y;
    if (x == 0 && y == 0) return {};
    PlannedEvent event;
    event.kind = PlannedEvent::Kind::Scroll;
    event.flags = heldFlags();
    event.point = position;
    event.scrollX = x;
    event.scrollY = y;
    return planOf({event});
}

QList<PlannedEvent> InputPlanner::releaseAll()
{
    QList<PlannedEvent> events;
    // Buttons first: a modifier that is still held must not turn a button release into a modified one at the end.
    while (!m_buttons.isEmpty()) {
        const HeldButton held = m_buttons.takeLast();
        PlannedEvent event;
        event.kind = PlannedEvent::Kind::MouseButton;
        event.flags = heldFlags();
        event.point = m_position;
        event.button = held.button;
        event.clickState = held.clickState;
        events.append(event);
    }
    while (!m_keys.isEmpty()) {
        const HeldKey held = m_keys.takeLast();
        events.append(eventFor(held, false)); // flags after the removal: a released modifier drops its bit
    }
    m_capsDown = false;
    m_positionKnown = false;
    m_lastClickCount = 0;
    m_scrollRemainderX = 0;
    m_scrollRemainderY = 0;
    return events;
}

bool InputPlanner::holdsAnything() const
{
    return !m_keys.isEmpty() || !m_buttons.isEmpty();
}
}
