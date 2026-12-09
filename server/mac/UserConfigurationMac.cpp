// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "UserConfiguration.h"

// Per-user server preferences are not read on macOS yet: every account gets the host's own settings.
namespace KRdp::UserConfiguration
{
std::optional<QByteArray> readFile(const QString &, quint32)
{
    return std::nullopt;
}
std::optional<QString> userPath(quint32)
{
    return std::nullopt;
}
std::optional<QByteArray> readUser(quint32)
{
    return std::nullopt;
}
}
