// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Dropping root for good: the calls are injected so every step and every verification can be tested without being root.
#pragma once

#include <sys/types.h>

#include <functional>
#include <vector>

#include <QString>

namespace KRdp
{
/** The system calls the drop and its verification use; a failing call returns -1 with errno set (the fake sets \a error). */
struct PrivilegeCalls
{
    std::function<int(gid_t)> setgroupsTo; ///< setgroups(1, &gid)
    std::function<int(gid_t)> setgidTo;
    std::function<int(uid_t)> setuidTo;
    std::function<int(uid_t)> seteuidTo;
    std::function<uid_t()> getuid, geteuid;
    std::function<gid_t()> getgid, getegid;
    std::function<std::vector<gid_t>()> groups; ///< getgroups
    std::function<int()> lastError; ///< errno after a failed call
};

enum class DropResult { Ok, CallFailed, NotVerified };

/**
 * setgroups, setgid, setuid to the target, then verify: the four ids equal the target, the supplementary group list is exactly the
 * target gid, and (target not root) root cannot be regained: setuid(0) and seteuid(0) both FAIL. Anything else is NotVerified and the
 * caller must post nothing. \a log gets stage names and numbers, never more.
 */
inline DropResult dropPrivileges(uid_t uid, gid_t gid, const PrivilegeCalls &sys, const std::function<void(const QString &)> &log)
{
    if (sys.setgroupsTo(gid) != 0 || sys.setgidTo(gid) != 0 || sys.setuidTo(uid) != 0) {
        log(QStringLiteral("stage=drop-failed errno=%1").arg(sys.lastError()));
        return DropResult::CallFailed;
    }
    const bool idsMatch = sys.getuid() == uid && sys.geteuid() == uid && sys.getgid() == gid && sys.getegid() == gid;
    const std::vector<gid_t> groups = sys.groups();
    const bool groupsMatch = groups.size() == 1 && groups[0] == gid;
    bool rootBack = false;
    if (uid != 0) rootBack = sys.setuidTo(0) == 0 || sys.seteuidTo(0) == 0;
    log(QStringLiteral("stage=dropped-verified ids=%1 groups=%2 root-regained=%3").arg(idsMatch ? 1 : 0).arg(groupsMatch ? 1 : 0).arg(rootBack ? 1 : 0));
    return idsMatch && groupsMatch && !rootBack ? DropResult::Ok : DropResult::NotVerified;
}
}
