// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "CameraAvailability.h"

namespace KRdp::CameraAvailability
{
QString reason(const QString &)
{
    return QStringLiteral("Camera sharing is not available when the remote computer is a Mac.");
}
}
