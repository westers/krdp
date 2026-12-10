// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacSystem.h"

#include <ApplicationServices/ApplicationServices.h>

#include <QDebug>

#include <dlfcn.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>

#include <iterator>

namespace KRdp
{
namespace
{
enum class Method { Sac, Keys };
// Task 22's verdict (Decision D1). Two calls in a row start with different methods, so a method that is accepted but does not lock
// is followed by the other one.
constexpr Method kMethods[] = {Method::Sac, Method::Keys};

/** The private login-framework call. False when the framework or the symbol is not there. */
bool lockWithSac()
{
    static const auto function = []() -> void (*)() {
        void *library = ::dlopen("/System/Library/PrivateFrameworks/login.framework/login", RTLD_LAZY | RTLD_LOCAL);
        return library ? reinterpret_cast<void (*)()>(::dlsym(library, "SACLockScreenImmediate")) : nullptr;
    }();
    if (!function) return false;
    function();
    return true;
}

/** Control-Command-Q as six key events built first and posted together, so a failure never leaves a modifier down. */
bool lockWithKeys()
{
    CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!source) return false;
    struct Step {
        CGKeyCode code;
        bool down;
        CGEventFlags flags;
    };
    const CGEventFlags control = kCGEventFlagMaskControl;
    const CGEventFlags both = kCGEventFlagMaskControl | kCGEventFlagMaskCommand;
    // Virtual key codes: Control 0x3B, Command 0x37, Q 0x0C.
    const Step steps[] = {{0x3B, true, control}, {0x37, true, both}, {0x0C, true, both}, {0x0C, false, both}, {0x37, false, control}, {0x3B, false, 0}};
    CGEventRef events[6] = {};
    bool ok = true;
    for (int i = 0; i < 6; ++i) {
        events[i] = CGEventCreateKeyboardEvent(source, steps[i].code, steps[i].down);
        if (events[i]) CGEventSetFlags(events[i], steps[i].flags);
        else ok = false;
    }
    if (ok) {
        for (CGEventRef event : events) {
            CGEventPost(kCGHIDEventTap, event);
            ::usleep(10 * 1000);
        }
    }
    for (CGEventRef event : events) {
        if (event) CFRelease(event);
    }
    CFRelease(source);
    return ok;
}

class MacScreenSession final : public ScreenSession
{
public:
    std::optional<bool> isLocked() const override
    {
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        // The key exists only while locked; an unreadable dictionary counts as locked (the 2b-ii rule, shared with MacInputEnvironment).
        const void *value = session ? CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked")) : nullptr;
        const bool keyPresent = value && CFGetTypeID(value) == CFBooleanGetTypeID();
        // Same rule as lockedFromSessionValue() in MacInputEnvironment.h, not included: that header pulls in the whole wire and Qt Gui.
        const bool locked = !session || (keyPresent && CFBooleanGetValue(static_cast<CFBooleanRef>(value)));
        if (session) CFRelease(session);
        if (locked) m_next = 0; // the next lock starts with the first method again
        return locked;
    }

    bool requestLock() override
    {
        // Keys typed into a locked screen would land in the password field: never.
        const bool lockedNow = isLocked().value_or(false);
        const size_t count = std::size(kMethods);
        for (size_t i = 0; i < count; ++i) {
            const Method method = kMethods[(m_next + i) % count];
            if (method == Method::Keys && lockedNow) continue;
            const bool accepted = method == Method::Sac ? lockWithSac() : lockWithKeys();
            if (!accepted) continue;
            qInfo() << "Lock: asked macOS to lock the screen through" << (method == Method::Sac ? "the login framework" : "Control-Command-Q");
            m_next = (m_next + i + 1) % count;
            return true;
        }
        return false;
    }

    QByteArray identity() const override
    {
        timeval boot{};
        size_t size = sizeof(boot);
        int mib[2] = {CTL_KERN, KERN_BOOTTIME};
        if (::sysctl(mib, 2, &boot, &size, nullptr, 0) != 0) return {};
        long long number = -1;
        CFDictionaryRef session = CGSessionCopyCurrentDictionary();
        if (session) {
            const void *value = CFDictionaryGetValue(session, CFSTR("kSCSecuritySessionID")); // the login session number (kCGSSessionIDKey is not in the dictionary on macOS 27)
            if (value && CFGetTypeID(value) == CFNumberGetTypeID()) CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberLongLongType, &number);
            CFRelease(session);
        }
        if (number < 0) return {}; // unknown: recovery then locks (the safe answer, Ruling R5)
        return "boot=" + QByteArray::number(qlonglong(boot.tv_sec)) + " session=" + QByteArray::number(qlonglong(number));
    }

private:
    mutable size_t m_next = 0;
};
}

std::shared_ptr<ScreenSession> makeMacScreenSession()
{
    return std::make_shared<MacScreenSession>();
}
}
