// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Dropping root for good: the calls are injected so every step and every verification can be tested without being root.
#pragma once

#include <sys/types.h>

#include <functional>
#include <vector>

#include <QString>
#include <QStringList>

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
    std::function<std::vector<gid_t>(uid_t, gid_t)> memberGroups; ///< getgrouplist for the target user (read before the drop); empty means unknown
    std::function<int()> lastError; ///< errno after a failed call
};

enum class DropResult { Ok, CallFailed, NotVerified };

/**
 * Pure decision: is the list getgroups returned after the drop acceptable? macOS getgroups does not return exactly what setgroups
 * set (it can be empty, hold the egid, or the account's directory groups), so the test is "no more access than the target account":
 * every gid is the target gid or one of the target's own groups (\a members), and none is 0 (wheel) or 80 (admin) unless the target
 * is root (the no-drop case). An empty list is acceptable.
 */
inline bool groupsAcceptable(uid_t targetUid, gid_t targetGid, const std::vector<gid_t> &groups, const std::vector<gid_t> &members)
{
    if (targetUid == 0) return true;
    for (const gid_t g : groups) {
        if (g == 0 || g == 80) return false;
        if (g == targetGid) continue;
        bool member = false;
        for (const gid_t m : members) member = member || m == g;
        if (!member) return false;
    }
    return true;
}

/**
 * setgroups, setgid, setuid to the target, then verify: the four ids equal the target, the supplementary group list passes groupsAcceptable,
 * and (target not root) root cannot be regained: setuid(0) and seteuid(0) both FAIL. Anything else is NotVerified and the
 * caller must post nothing. \a log gets stage names and numbers, never more.
 */
inline DropResult dropPrivileges(uid_t uid, gid_t gid, const PrivilegeCalls &sys, const std::function<void(const QString &)> &log)
{
    const std::vector<gid_t> members = sys.memberGroups ? sys.memberGroups(uid, gid) : std::vector<gid_t>{};
    if (sys.setgroupsTo(gid) != 0 || sys.setgidTo(gid) != 0 || sys.setuidTo(uid) != 0) {
        log(QStringLiteral("stage=drop-failed errno=%1").arg(sys.lastError()));
        return DropResult::CallFailed;
    }
    const bool idsMatch = sys.getuid() == uid && sys.geteuid() == uid && sys.getgid() == gid && sys.getegid() == gid;
    const std::vector<gid_t> groups = sys.groups();
    const bool groupsMatch = groupsAcceptable(uid, gid, groups, members);
    QStringList gidText;
    for (const gid_t g : groups) gidText << QString::number(g);
    bool rootBack = false;
    if (uid != 0) rootBack = sys.setuidTo(0) == 0 || sys.seteuidTo(0) == 0;
    const bool ok = idsMatch && groupsMatch && !rootBack;
    log(QStringLiteral("stage=dropped-verified result=%1 reason=%2 ids=%3 groups-ok=%4 root-regained=%5 group-count=%6 gids=[%7] allowed-count=%8")
            .arg(ok ? QStringLiteral("ok") : QStringLiteral("refused"))
            .arg(ok ? QStringLiteral("none") : !idsMatch ? QStringLiteral("ids") : !groupsMatch ? QStringLiteral("groups") : QStringLiteral("root-regained"))
            .arg(idsMatch ? 1 : 0)
            .arg(groupsMatch ? 1 : 0)
            .arg(rootBack ? 1 : 0)
            .arg(groups.size())
            .arg(gidText.join(QLatin1Char(' ')))
            .arg(members.size()));
    return ok ? DropResult::Ok : DropResult::NotVerified;
}
}
