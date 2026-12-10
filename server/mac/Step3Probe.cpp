// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway (plan 3, Tasks 22 and 23): removed in Task 33. Prints state and timings, never input or secrets.
#include "Step3Probe.h"

#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/pwr_mgt/IOPMLib.h>

#include <dlfcn.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#define SAY(...) \
    do { \
        std::printf("probe: " __VA_ARGS__); \
        std::printf("\n"); \
        std::fflush(stdout); \
    } while (0)

namespace KRdp
{
namespace
{
using Clock = std::chrono::steady_clock;

long long elapsedMs(Clock::time_point since)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
}

/** 1 locked, 0 not locked, -1 there is no session dictionary. A dictionary without the key is the unlocked case. */
int lockedState()
{
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (!session) return -1;
    int result = 0;
    const void *value = CFDictionaryGetValue(session, CFSTR("CGSSessionScreenIsLocked"));
    if (value && CFGetTypeID(value) == CFBooleanGetTypeID() && CFBooleanGetValue(static_cast<CFBooleanRef>(value))) result = 1;
    CFRelease(session);
    return result;
}

int onlineDisplays()
{
    CGDirectDisplayID ids[16];
    uint32_t count = 0;
    if (CGGetOnlineDisplayList(16, ids, &count) != kCGErrorSuccess) return -1;
    return int(count);
}

bool mainDisplayAsleep()
{
    return CGDisplayIsAsleep(CGMainDisplayID());
}

void printState()
{
    SAY("locked=%d", lockedState());
    SAY("display-asleep=%d online-displays=%d", mainDisplayAsleep() ? 1 : 0, onlineDisplays());
    SAY("accessibility-trusted=%d", AXIsProcessTrusted() ? 1 : 0);
    timeval boot{};
    size_t size = sizeof(boot);
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (::sysctl(mib, 2, &boot, &size, nullptr, 0) == 0) SAY("boot-seconds=%lld", static_cast<long long>(boot.tv_sec));
    CFDictionaryRef session = CGSessionCopyCurrentDictionary();
    if (!session) {
        SAY("session=none");
        return;
    }
    // Key names, then the login session number below.
    std::vector<const void *> keys(size_t(CFDictionaryGetCount(session)));
    CFDictionaryGetKeysAndValues(session, keys.data(), nullptr);
    for (const void *key : keys) {
        char name[160];
        if (CFGetTypeID(key) == CFStringGetTypeID() && CFStringGetCString(static_cast<CFStringRef>(key), name, sizeof(name), kCFStringEncodingUTF8)) {
            SAY("session-key=%s", name);
        }
    }
    // The login session numbers (not secrets): a later login differs, the same login keeps them.
    // kCGSSessionIDKey is not in the dictionary on this macOS, so the numeric candidates are printed by name.
    const char *const numberKeys[] = {"kCGSSessionIDKey", "kSCSecuritySessionID", "kCGSSessionAuditIDKey", "kCGSSessionGroupIDKey", "kCGSSessionUserIDKey"};
    for (const char *key : numberKeys) {
        CFStringRef name = CFStringCreateWithCString(nullptr, key, kCFStringEncodingUTF8);
        const void *value = CFDictionaryGetValue(session, name);
        CFRelease(name);
        long long number = 0;
        if (value && CFGetTypeID(value) == CFNumberGetTypeID() && CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt64Type, &number)) {
            SAY("session-number %s=%lld", key, number);
        } else {
            SAY("session-number %s=none", key);
        }
    }
    CFRelease(session);
}

int waitForLock(int limitMs)
{
    const auto start = Clock::now();
    while (elapsedMs(start) < limitMs) {
        if (lockedState() == 1) {
            SAY("locked-after-ms=%lld", elapsedMs(start));
            return 0;
        }
        ::usleep(50 * 1000);
    }
    SAY("not-locked-after-ms=%lld", elapsedMs(start));
    return 5;
}

int lockWithSac()
{
    SAY("locked-before=%d", lockedState());
    void *library = ::dlopen("/System/Library/PrivateFrameworks/login.framework/login", RTLD_LAZY | RTLD_LOCAL);
    SAY("login-framework=%s", library ? "loaded" : "missing");
    using Function = void (*)();
    Function lock = library ? reinterpret_cast<Function>(::dlsym(library, "SACLockScreenImmediate")) : nullptr;
    SAY("SACLockScreenImmediate=%s", lock ? "found" : "missing");
    if (!lock) return 3;
    lock();
    return waitForLock(5000);
}

int lockWithKeys()
{
    if (lockedState() != 0) {
        SAY("refused: the Mac is locked or its state is unknown; not typing into it");
        return 4;
    }
    CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    if (!source) {
        SAY("no event source");
        return 3;
    }
    struct Step {
        CGKeyCode code;
        bool down;
        CGEventFlags flags;
    };
    const CGEventFlags control = kCGEventFlagMaskControl;
    const CGEventFlags both = kCGEventFlagMaskControl | kCGEventFlagMaskCommand;
    // Control down, Command down, Q down and up, Command up, Control up (virtual key codes 0x3B, 0x37, 0x0C).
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
    if (!ok) {
        SAY("could not create the key events");
        return 3;
    }
    return waitForLock(5000);
}

int wake()
{
    SAY("asleep-before=%d online-before=%d", mainDisplayAsleep() ? 1 : 0, onlineDisplays());
    IOPMAssertionID activity = kIOPMNullAssertionID;
    IOPMAssertionID display = kIOPMNullAssertionID;
    IOPMAssertionID system = kIOPMNullAssertionID;
    const IOReturn a = IOPMAssertionDeclareUserActivity(CFSTR("Farside step3 probe"), kIOPMUserActiveLocal, &activity);
    const IOReturn b = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn, CFSTR("Farside step3 probe"), &display);
    const IOReturn c = IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn, CFSTR("Farside step3 probe"), &system);
    SAY("declare-activity=0x%x prevent-display-sleep=0x%x prevent-system-sleep=0x%x", unsigned(a), unsigned(b), unsigned(c));
    const auto start = Clock::now();
    bool awake = false;
    while (!awake && elapsedMs(start) < 10000) {
        const bool asleep = mainDisplayAsleep();
        const int online = onlineDisplays();
        SAY("t=%lld asleep=%d online=%d locked=%d", elapsedMs(start), asleep ? 1 : 0, online, lockedState());
        if (!asleep && online > 0) {
            awake = true;
            SAY("awake-after-ms=%lld", elapsedMs(start));
        } else {
            ::usleep(500 * 1000);
        }
    }
    if (!awake) SAY("never-awake-in-ms=%lld", elapsedMs(start));
    ::sleep(3);
    SAY("still-awake-3s-later=%d", (!mainDisplayAsleep() && onlineDisplays() > 0) ? 1 : 0);
    SAY("holding-15s: read pmset -g assertions now");
    ::sleep(15);
    if (b == kIOReturnSuccess) IOPMAssertionRelease(display);
    if (c == kIOReturnSuccess) IOPMAssertionRelease(system);
    if (a == kIOReturnSuccess) IOPMAssertionRelease(activity);
    SAY("released");
    return awake ? 0 : 5;
}
}

int runStep3Probe(const char *name)
{
    int result = 2;
    if (std::strcmp(name, "state") == 0) {
        printState();
        result = 0;
    } else if (std::strcmp(name, "lock-sac") == 0) {
        printState();
        result = lockWithSac();
    } else if (std::strcmp(name, "lock-keys") == 0) {
        printState();
        result = lockWithKeys();
    } else if (std::strcmp(name, "wake") == 0) {
        result = wake();
    } else {
        SAY("unknown probe %s", name);
    }
    SAY("done rc=%d", result);
    return result;
}
}
