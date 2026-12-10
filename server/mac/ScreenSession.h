// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>

#include <optional>

namespace KRdp
{
/** What the worker needs to know and do about the Mac's screen lock. The real one is MacScreenSession; tests use a fake. */
class ScreenSession
{
public:
    virtual ~ScreenSession() = default;
    /** Whether the screen is locked now; none when the session state cannot be read. */
    virtual std::optional<bool> isLocked() const = 0;
    /**
     * Asks macOS to lock the screen. True when a method accepted the request; that says nothing about the lock itself
     * (the caller reads isLocked() to confirm). Two calls in a row may use different methods.
     */
    virtual bool requestLock() = 0;
    /** Which boot and which login this is (Ruling R5): different after a reboot and after a logout and login. Empty when unknown. */
    virtual QByteArray identity() const = 0;
};
}
