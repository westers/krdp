// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CGEventPoster.h"

#import <AppKit/AppKit.h> // NSEvent: the media keys
#import <ApplicationServices/ApplicationServices.h>

#include <QDebug>
#include <QThread>

#include <utility>

#include "CGEventMapping.h"

namespace KRdp
{
namespace
{
class CGEventPoster final : public EventPoster
{
public:
    CGEventPoster()
        : m_source(CGEventSourceCreate(kCGEventSourceStateHIDSystemState))
    {
        if (!m_source) qWarning() << "Cannot create the input event source: input will not reach this Mac";
    }
    ~CGEventPoster() override
    {
        if (m_source) CFRelease(m_source);
    }

    void post(const PlannedEvent &event) override
    {
        switch (event.kind) {
        case PlannedEvent::Kind::Key:
            postKey(event);
            break;
        case PlannedEvent::Kind::Text:
            postText(event);
            break;
        case PlannedEvent::Kind::MouseMove:
            postMouse(kCGEventMouseMoved, kCGMouseButtonLeft, event);
            break;
        case PlannedEvent::Kind::MouseDrag:
            postMouse(CGEventMapping::mouseDrag(event.button), CGEventMapping::createButton(event.button), event);
            break;
        case PlannedEvent::Kind::MouseButton:
            postMouse(event.down ? CGEventMapping::mouseDown(event.button) : CGEventMapping::mouseUp(event.button),
                      CGEventMapping::createButton(event.button), event);
            break;
        case PlannedEvent::Kind::Scroll:
            postScroll(event);
            break;
        case PlannedEvent::Kind::MediaKey:
            postMedia(event);
            break;
        }
        if (event.pauseAfterMs != 0) QThread::msleep(event.pauseAfterMs);
    }

private:
    /** Sets the flags, posts and releases \a created; false (and one log line per worker) when it could not be created. */
    bool finish(CGEventRef created, quint64 flags)
    {
        if (!created) {
            if (!std::exchange(m_createFailureLogged, true)) qWarning() << "macOS refused to create an input event";
            return false;
        }
        CGEventSetFlags(created, CGEventFlags(flags));
        CGEventPost(kCGHIDEventTap, created);
        CFRelease(created);
        return true;
    }

    void postKey(const PlannedEvent &event)
    {
        CGEventRef created = CGEventCreateKeyboardEvent(m_source, CGKeyCode(event.keyCode), event.down);
        if (created && event.autorepeat) CGEventSetIntegerValueField(created, kCGKeyboardEventAutorepeat, 1);
        finish(created, event.flags);
    }

    // A character with no key of its own: one key event pair carrying the character as its text. The key code (0) is only a
    // placeholder that some apps read instead of the text, so Command and Control are stripped: typed text is never a shortcut.
    void postText(const PlannedEvent &event)
    {
        const UniChar *characters = reinterpret_cast<const UniChar *>(event.text.utf16());
        for (const bool down : {true, false}) {
            CGEventRef created = CGEventCreateKeyboardEvent(m_source, 0, down);
            if (created) CGEventKeyboardSetUnicodeString(created, UniCharCount(event.text.size()), characters);
            finish(created, CGEventMapping::textFlags(event.flags));
        }
    }

    void postMouse(CGEventType type, CGMouseButton createButton, const PlannedEvent &event)
    {
        CGEventRef created = CGEventCreateMouseEvent(m_source, type, CGPointMake(event.point.x(), event.point.y()), createButton);
        if (created) {
            if (event.kind == PlannedEvent::Kind::MouseButton) CGEventSetIntegerValueField(created, kCGMouseEventClickState, event.clickState);
            if (event.kind == PlannedEvent::Kind::MouseButton || event.kind == PlannedEvent::Kind::MouseDrag) {
                if (CGEventMapping::needsButtonNumber(event.button)) CGEventSetIntegerValueField(created, kCGMouseEventButtonNumber, event.button);
            }
            if (event.kind == PlannedEvent::Kind::MouseMove || event.kind == PlannedEvent::Kind::MouseDrag) {
                CGEventSetIntegerValueField(created, kCGMouseEventDeltaX, qRound64(event.delta.x()));
                CGEventSetIntegerValueField(created, kCGMouseEventDeltaY, qRound64(event.delta.y()));
            }
        }
        finish(created, event.flags);
    }

    void postScroll(const PlannedEvent &event)
    {
        // Pixel units; wheel 1 is vertical, wheel 2 horizontal. The event is delivered where the pointer is.
        finish(CGEventCreateScrollWheelEvent2(m_source, kCGScrollEventUnitPixel, 2, event.scrollY, event.scrollX, 0), event.flags);
    }

    // Media keys (Ruling R15): a system-defined NSEvent, subtype 8, converted to a CGEvent and posted to the same HID tap.
    // Whether macOS acts on one posted by this process is proven only live (G-B7).
    void postMedia(const PlannedEvent &event)
    {
        @autoreleasepool {
            NSEvent *media = [NSEvent otherEventWithType:NSEventTypeSystemDefined
                                                location:NSZeroPoint
                                           modifierFlags:NSEventModifierFlags(quint64(CGEventMapping::mediaState(event.down)) | CGEventMapping::mediaModifierFlags(event.flags))
                                               timestamp:0
                                            windowNumber:0
                                                 context:nil
                                                 subtype:CGEventMapping::MediaEventSubtype
                                                   data1:NSInteger(CGEventMapping::mediaData1(event.mediaKey, event.down))
                                                   data2:-1];
            CGEventRef created = media.CGEvent; // owned by the NSEvent: never released here
            if (!created) {
                if (!std::exchange(m_createFailureLogged, true)) qWarning() << "macOS refused to create an input event";
                return;
            }
            CGEventPost(kCGHIDEventTap, created);
        }
    }

    CGEventSourceRef m_source = nullptr;
    bool m_createFailureLogged = false;
};
}

std::unique_ptr<EventPoster> makeCGEventPoster()
{
    return std::make_unique<CGEventPoster>();
}
}
