// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QStringList>

#include <memory>
#include <optional>

namespace KRdp
{
enum class PermissionKind {
    ScreenRecording, ///< "Screen & System Audio Recording"
    Accessibility, ///< "Accessibility": the control and the posting of input events
};

/** The name System Settings shows. */
QString permissionName(PermissionKind kind);

/** What macOS lets this worker do. Accessibility covers both the control and the posting of input events. */
struct PermissionState {
    bool screenRecording = false;
    bool accessibility = false;
    bool all() const { return screenRecording && accessibility; }
    /** The wire tokens of what is missing, "screen-recording,accessibility": the Error record's detail. */
    QByteArray missingTokens() const;
    /** Names as System Settings shows them. */
    QStringList missingNames() const;
    /** What the grant run asks for next: Screen Recording first, then Accessibility (D5). None when everything is allowed. */
    std::optional<PermissionKind> firstMissing() const;
};

/** The macOS permission checks, behind an interface so the worker is tested with a fake. */
class Permissions
{
public:
    virtual ~Permissions() = default;
    /** Never prompts. */
    virtual PermissionState check() const = 0;
    /** Asks macOS for ONE permission: prompts the person at the Mac. Only for the grant run, one kind per run. */
    virtual void request(PermissionKind kind) = 0;
    static std::unique_ptr<Permissions> system();
};
}
