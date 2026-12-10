// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "Permissions.h"

#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>

#include <QDateTime>
#include <QDebug>

namespace KRdp
{
QString permissionName(PermissionKind kind)
{
    return kind == PermissionKind::ScreenRecording ? QStringLiteral("Screen & System Audio Recording") : QStringLiteral("Accessibility");
}

QByteArray PermissionState::missingTokens() const
{
    QByteArrayList tokens;
    if (!screenRecording) tokens.append("screen-recording");
    if (!accessibility) tokens.append("accessibility");
    return tokens.join(',');
}

QStringList PermissionState::missingNames() const
{
    QStringList names;
    if (!screenRecording) names.append(permissionName(PermissionKind::ScreenRecording));
    if (!accessibility) names.append(permissionName(PermissionKind::Accessibility));
    return names;
}

std::optional<PermissionKind> PermissionState::firstMissing() const
{
    if (!screenRecording) return PermissionKind::ScreenRecording;
    if (!accessibility) return PermissionKind::Accessibility;
    return std::nullopt;
}

namespace
{
/** Asks the system for the focused application: fails with kAXErrorAPIDisabled once Accessibility is revoked. */
bool liveAccessibilityWorks()
{
    AXUIElementRef system = AXUIElementCreateSystemWide();
    CFTypeRef value = nullptr;
    const AXError error = AXUIElementCopyAttributeValue(system, kAXFocusedApplicationAttribute, &value);
    if (value) CFRelease(value);
    CFRelease(system);
    return accessibilityFromAxError(static_cast<int>(error));
}

class SystemPermissions final : public Permissions
{
public:
    PermissionState check() const override
    {
        const bool screen = CGPreflightScreenCaptureAccess();
        const bool ax = AXIsProcessTrusted();
        const bool postEvent = CGPreflightPostEventAccess();
        const bool axLive = liveAccessibilityWorks();
        static qint64 lastLog = 0;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (now - lastLog >= 10) {
            lastLog = now;
            qInfo().noquote() << QStringLiteral("Permissions: screen=%1 ax=%2 postEvent=%3 axLive=%4").arg(screen).arg(ax).arg(postEvent).arg(axLive);
        }
        return {screen, ax && postEvent && axLive};
    }

    void request(PermissionKind kind) override
    {
        if (kind == PermissionKind::ScreenRecording) {
            if (!CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();
            return;
        }
        const void *keys[] = {kAXTrustedCheckOptionPrompt};
        const void *values[] = {kCFBooleanTrue};
        CFDictionaryRef options = CFDictionaryCreate(nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        AXIsProcessTrustedWithOptions(options);
        CFRelease(options);
        if (!CGPreflightPostEventAccess()) CGRequestPostEventAccess();
    }
};
}

std::unique_ptr<Permissions> Permissions::system()
{
    return std::make_unique<SystemPermissions>();
}
}
