// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include "InputPlanner.h"

namespace KRdp
{
/** What the sink needs to know about the Mac for each key. The real one is MacInputEnvironment.mm; tests use a fake. */
class InputEnvironment
{
public:
    virtual ~InputEnvironment() = default;
    /** Whether the lock screen is up and whether the keyboard layout is U.S./ABC. An unknown layout is reported as not U.S. */
    virtual InputContext context() const = 0;
    /** macOS "secure event input" (a password field has focus). Only for the log line. */
    virtual bool secureInputEnabled() const = 0;
};

/** The two layouts on which a U.S. key position types the U.S. character (the spike unlocked the Mac on U.S.). */
inline bool isUsLayoutId(const QString &inputSourceId)
{
    return inputSourceId == QLatin1String("com.apple.keylayout.US") || inputSourceId == QLatin1String("com.apple.keylayout.ABC");
}
}
