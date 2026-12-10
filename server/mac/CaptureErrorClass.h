// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

namespace KRdp
{
/**
 * Pure classification of a ScreenCaptureKit error (no API call, so a test feeds it fake values).
 *
 * Only SCStream's own "user declined" error (SCStreamErrorUserDeclined, -3801, in SCStreamErrorDomain) is permission-denied,
 * which makes the supervisor stop for good. CGPreflightScreenCaptureAccess() can disagree with ScreenCaptureKit when the
 * worker runs under a LaunchAgent, so a false preflight alone must never turn another error into a permanent stop: it is
 * only reported in the log so the gate can tell. Everything else is transient and the supervisor retries.
 */
struct CaptureErrorClass {
    enum class Kind { Transient, PermissionDenied };
    Kind kind = Kind::Transient;
    /** Which rule matched, for the log: "user-declined", "other-stream-error" or "foreign-error". */
    const char *branch = "foreign-error";
};

inline constexpr int kScStreamErrorUserDeclined = -3801;
inline constexpr char kScStreamErrorDomain[] = "com.apple.ScreenCaptureKit.SCStreamErrorDomain";

inline CaptureErrorClass classifyCaptureError(const QString &domain, long long code, bool preflightAllows)
{
    Q_UNUSED(preflightAllows) // deliberately not a deciding input, see above
    if (domain != QLatin1String(kScStreamErrorDomain)) return {CaptureErrorClass::Kind::Transient, "foreign-error"};
    if (code == kScStreamErrorUserDeclined) return {CaptureErrorClass::Kind::PermissionDenied, "user-declined"};
    return {CaptureErrorClass::Kind::Transient, "other-stream-error"};
}
}
