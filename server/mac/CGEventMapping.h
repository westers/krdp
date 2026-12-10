// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <CoreGraphics/CoreGraphics.h>

#include <QtGlobal>

namespace KRdp::CGEventMapping
{
// Button numbers are the planner's: 0 left, 1 right, 2 middle, 3 back, 4 forward.
inline CGEventType mouseDown(quint8 button)
{
    return button == 0 ? kCGEventLeftMouseDown : button == 1 ? kCGEventRightMouseDown : kCGEventOtherMouseDown;
}
inline CGEventType mouseUp(quint8 button)
{
    return button == 0 ? kCGEventLeftMouseUp : button == 1 ? kCGEventRightMouseUp : kCGEventOtherMouseUp;
}
inline CGEventType mouseDrag(quint8 button)
{
    return button == 0 ? kCGEventLeftMouseDragged : button == 1 ? kCGEventRightMouseDragged : kCGEventOtherMouseDragged;
}
/** The button argument of CGEventCreateMouseEvent (it knows three); a higher number is also set as kCGMouseEventButtonNumber. */
inline CGMouseButton createButton(quint8 button)
{
    return button == 0 ? kCGMouseButtonLeft : button == 1 ? kCGMouseButtonRight : kCGMouseButtonCenter;
}
inline bool needsButtonNumber(quint8 button)
{
    return button >= 2;
}

/** The flags of a text event (a character with no key of its own): Command and Control are dropped so typed text never acts as a shortcut. */
inline quint64 textFlags(quint64 flags)
{
    return flags & ~quint64(kCGEventFlagMaskCommand | kCGEventFlagMaskControl);
}
/** The modifier bits a media key event may carry: Shift, Control, Option and Command only (no Caps Lock or other bits). */
inline quint64 mediaModifierFlags(quint64 flags)
{
    return flags & quint64(kCGEventFlagMaskShift | kCGEventFlagMaskControl | kCGEventFlagMaskAlternate | kCGEventFlagMaskCommand);
}

// Media keys are system-defined events (NX_SUBTYPE_AUX_CONTROL_BUTTONS = 8), not key codes. data1 holds the NX_KEYTYPE_* in its
// high half and the state in its low half; the same state value is also the event's modifier-flag word (Ruling R15).
inline constexpr short MediaEventSubtype = 8;
inline constexpr qint64 mediaState(bool down)
{
    return down ? 0xA00 : 0xB00;
}
inline constexpr qint64 mediaData1(quint8 nxKey, bool down)
{
    return (qint64(nxKey) << 16) | mediaState(down);
}
}
