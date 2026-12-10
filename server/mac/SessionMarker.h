// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>

#include <optional>

namespace KRdp
{
/** The note that says "a session is open": written when the first viewer is active, removed when the lock is confirmed (Ruling R5). */
class SessionMarker
{
public:
    virtual ~SessionMarker() = default;
    /** The identity the marker holds (possibly empty); none when there is no valid marker. */
    virtual std::optional<QByteArray> read() const = 0;
    /** Replaces the marker. False when it cannot be written. */
    virtual bool write(const QByteArray &identity) = 0;
    /** Removes the marker. Safe when there is none. */
    virtual void clear() = 0;
};
}
