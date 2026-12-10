// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "InputPlanner.h"

#include <algorithm>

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
}

InputPlanner::InputPlanner() = default;

InputPlanner::InputPlanner(const InputPlannerOptions &options)
    : m_options(options)
{
}

Plan InputPlanner::plan(const ConsoleWorkerWire::Input &input, const QPointF &position, qint64 nowMs, const InputContext &context)
{
    Q_UNUSED(position)
    Q_UNUSED(nowMs)
    switch (input.type) {
    case Type::Key:
        return input.nativeScanCode != 0 ? planKey(input, context) : planText(input, context);
    case Type::Mouse:
    case Type::Wheel:
    case Type::RelativePointer:
        break; // pointer input is planned from the next task on; relative pointer is never supported (Ruling R3)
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

QList<PlannedEvent> InputPlanner::releaseAll()
{
    QList<PlannedEvent> events;
    while (!m_keys.isEmpty()) {
        const HeldKey held = m_keys.takeLast();
        events.append(eventFor(held, false)); // flags after the removal: a released modifier drops its bit
    }
    m_capsDown = false;
    return events;
}

bool InputPlanner::holdsAnything() const
{
    return !m_keys.isEmpty();
}
}
