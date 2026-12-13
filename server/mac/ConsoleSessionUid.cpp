// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The console session as the registry reports it (IOConsoleUsers). No window-server call.
#include "ConsoleSessionUid.h"
#include "PrivilegeDrop.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include <grp.h>
#include <pwd.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <optional>

namespace KRdp
{
/** IOConsoleUsers (IORegistry root) reduced to plain entries; empty when the property is missing. */
std::vector<ConsoleSessionEntry> readConsoleUsers()
{
    std::vector<ConsoleSessionEntry> entries;
    const io_registry_entry_t root = IORegistryGetRootEntry(kIOMainPortDefault);
    if (root == IO_OBJECT_NULL) return entries;
    CFTypeRef property = IORegistryEntryCreateCFProperty(root, CFSTR("IOConsoleUsers"), kCFAllocatorDefault, 0);
    IOObjectRelease(root);
    if (!property) return entries;
    if (CFGetTypeID(property) == CFArrayGetTypeID()) {
        const CFArrayRef array = static_cast<CFArrayRef>(property);
        for (CFIndex i = 0; i < CFArrayGetCount(array); ++i) {
            const CFTypeRef item = CFArrayGetValueAtIndex(array, i);
            if (!item || CFGetTypeID(item) != CFDictionaryGetTypeID()) continue;
            const CFDictionaryRef dictionary = static_cast<CFDictionaryRef>(item);
            const auto number = [&](CFStringRef key) -> std::optional<qint64> {
                const CFTypeRef raw = CFDictionaryGetValue(dictionary, key);
                if (!raw || CFGetTypeID(raw) != CFNumberGetTypeID() || CFNumberIsFloatType(static_cast<CFNumberRef>(raw))) return std::nullopt;
                long long value = 0;
                if (!CFNumberGetValue(static_cast<CFNumberRef>(raw), kCFNumberLongLongType, &value)) return std::nullopt;
                return qint64(value);
            };
            const auto flag = [&](CFStringRef key) {
                const CFTypeRef raw = CFDictionaryGetValue(dictionary, key);
                return raw && CFGetTypeID(raw) == CFBooleanGetTypeID() && CFBooleanGetValue(static_cast<CFBooleanRef>(raw));
            };
            ConsoleSessionEntry entry;
            entry.onConsole = flag(CFSTR("kCGSSessionOnConsoleKey"));
            entry.uid = number(CFSTR("kCGSSessionUserIDKey"));
            entry.gid = number(CFSTR("kCGSSessionGroupIDKey"));
            const CFTypeRef done = CFDictionaryGetValue(dictionary, CFSTR("kCGSessionLoginDoneKey"));
            if (done && CFGetTypeID(done) == CFBooleanGetTypeID()) entry.loginDone = CFBooleanGetValue(static_cast<CFBooleanRef>(done));
            entries.push_back(entry);
        }
    }
    CFRelease(property);
    return entries;
}

bool consoleSessionPresent()
{
    return selectConsoleSession(readConsoleUsers()).has_value();
}

bool waitForConsoleSession(int timeoutMs)
{
    for (int waited = 0; waited <= timeoutMs; waited += 200) {
        if (selectConsoleSession(readConsoleUsers())) return true;
        ::usleep(200 * 1000);
    }
    return false;
}

int dropToConsoleUid(const std::function<void(const QString &)> &log)
{
    const auto session = selectConsoleSession(readConsoleUsers());
    if (!session) {
        log(QStringLiteral("stage=console-uid-missing"));
        return 5;
    }
    if (const char *problem = consoleSessionIdProblem(*session)) {
        log(QStringLiteral("stage=console-uid-missing key=%1 (absent, not an integer, or outside 0..65535)").arg(QLatin1String(problem)));
        return 5;
    }
    const uid_t uid = uid_t(*session->uid);
    const gid_t gid = gid_t(*session->gid);
    log(QStringLiteral("console-session uid=%1 gid=%2 login-done=%3").arg(uid).arg(gid).arg(session->loginDone ? (*session->loginDone ? 1 : 0) : -1));
    if (uid == ::geteuid()) {
        log(QStringLiteral("stage=drop-not-needed"));
        return 0;
    }
    PrivilegeCalls sys;
    sys.setgroupsTo = [](gid_t g) { return ::setgroups(1, &g); };
    sys.setgidTo = [](gid_t g) { return ::setgid(g); };
    sys.setuidTo = [](uid_t u) { return ::setuid(u); };
    sys.seteuidTo = [](uid_t u) { return ::seteuid(u); };
    sys.getuid = [] { return ::getuid(); };
    sys.geteuid = [] { return ::geteuid(); };
    sys.getgid = [] { return ::getgid(); };
    sys.getegid = [] { return ::getegid(); };
    sys.groups = [] {
        gid_t list[64];
        const int count = ::getgroups(64, list);
        return count < 0 ? std::vector<gid_t>{gid_t(-1), gid_t(-1)} : std::vector<gid_t>(list, list + count); // unreadable never matches
    };
    sys.memberGroups = [](uid_t u, gid_t g) {
        std::vector<gid_t> members{g};
        const struct passwd *entry = ::getpwuid(u);
        if (!entry) return members;
        int list[128];
        int count = 128;
        if (::getgrouplist(entry->pw_name, int(g), list, &count) >= 0)
            for (int i = 0; i < count; ++i) members.push_back(gid_t(list[i]));
        return members;
    };
    sys.lastError = [] { return errno; };
    switch (dropPrivileges(uid, gid, sys, log)) {
    case DropResult::Ok:
        return 0;
    case DropResult::CallFailed:
        return 6;
    case DropResult::NotVerified:
        return 10; // ExitDropUnverified
    }
    return 6;
}
}
