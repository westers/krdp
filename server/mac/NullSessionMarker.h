// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "SessionMarker.h"

namespace KRdp
{
/** The login-window worker keeps no marker and reads none: it has no home folder and never recovers a crashed session. */
class NullSessionMarker final : public SessionMarker
{
public:
    std::optional<QByteArray> read() const override { return std::nullopt; }
    bool write(const QByteArray &) override { return true; }
    void clear() override {}
};
}
