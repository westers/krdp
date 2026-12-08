// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "LayoutControl.h"
#include "krdp_export.h"

#include <QString>

namespace KRdp::CameraAvailability
{
// Read-only preflight of the configured camera bridge; empty when it is usable. Per platform.
KRDP_EXPORT QString reason(const QString &path);

inline QString virtualReason()
{
    return QStringLiteral("Camera sharing is unavailable for Virtual desktops because their isolated device access does not yet include a camera bridge. "
        "Use a configured Console connection for camera sharing.");
}

inline LayoutControl::DeviceCapabilities capabilities(LayoutControl::DeviceCapabilities base, const QString &reason)
{
    base.cameraUnavailableReason = reason;
    if (!reason.isEmpty()) base.cameraToggle = base.cameraReselect = false;
    return base;
}
}
