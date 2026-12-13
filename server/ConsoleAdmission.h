// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once

#include <QSet>

#include <optional>

#include "ConsoleHandoff.h"

namespace KRdp::ConsoleAdmission
{
/**
 * Which PAM-authenticated RDP user may see and drive the physical console
 * (AUD-C-1). The console host accepts any PAM user, so the desktop owner must
 * be checked here: an unlocked desktop belongs to its logind uid alone. The
 * SDDM greeter and a locked desktop show only a login/lock screen, which any
 * authenticated user may use (to log in, or to switch user). Re-evaluated on
 * every seat change: unlocking, or the greeter handing over to a desktop,
 * removes clients of other accounts.
 *
 * No uid (a configured non-PAM account, or not authenticated) never admits.
 */
inline bool allowed(const ConsoleHandoff::Target &seat, bool locked, std::optional<quint32> clientUid)
{
    if (!clientUid) {
        return false;
    }
    switch (seat.adapter) {
    case ConsoleSeat::Adapter::Greeter:
        return true;
    case ConsoleSeat::Adapter::PhysicalUser:
        return *clientUid == seat.uid || locked;
    case ConsoleSeat::Adapter::None:
        // Nothing is on the seat to see or drive; the next seat change
        // re-evaluates before any worker can become ready.
        return true;
    case ConsoleSeat::Adapter::VirtualUser:
        return false;
    }
    return false;
}

/**
 * The stricter rule of a platform without a greeter or shared lock screen (macOS): only the user whose desktop
 * is on the console, locked or not; at the login window only an account on the allow-list; nobody otherwise.
 * Root is never admitted, whatever the list holds or the seat reports.
 */
inline bool ownerOnly(const ConsoleHandoff::Target &seat, std::optional<quint32> clientUid, const QSet<quint32> &loginWindowUids = {})
{
    if (!clientUid || seat.adapter != ConsoleSeat::Adapter::PhysicalUser) {
        return false;
    }
    if (seat.kind == ConsoleHandoff::Target::Kind::LoginWindow) {
        return *clientUid != 0 && loginWindowUids.contains(*clientUid);
    }
    return seat.kind == ConsoleHandoff::Target::Kind::User && *clientUid != 0 && *clientUid == seat.uid;
}
}
