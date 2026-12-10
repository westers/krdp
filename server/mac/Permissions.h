// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QStringList>

#include <cstring>
#include <functional>
#include <memory>
#include <optional>

namespace KRdp
{
enum class PermissionKind {
    ScreenRecording, ///< "Screen & System Audio Recording"
    Accessibility, ///< "Accessibility": the control and the posting of input events
};

/** The argument that makes the worker executable a one-shot Accessibility probe (see runAccessibilityProbe). */
constexpr const char *ProbeAccessibilityArgument = "--probe-accessibility";
/** How long the parent waits for the probe child before it gives up on that probe. */
constexpr int ProbeTimeoutMs = 2000;

/** True when the command line asks for the probe. The probe branch of main() runs before anything else starts. */
inline bool wantsAccessibilityProbe(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], ProbeAccessibilityArgument) == 0) return true;
    }
    return false;
}

/**
 * AXIsProcessTrusted() and CGPreflightPostEventAccess() keep answering "true" in a running process after the grant is
 * revoked, but a fresh process reads the truth. So the worker asks a short-lived child (its own executable with
 * ProbeAccessibilityArgument): exit 0 = trusted, exit 1 = not trusted.
 */
struct ProbeResult {
    bool started = false; ///< the child was seen to start
    bool timedOut = false;
    bool crashed = false;
    int exitCode = -1;
};

/** What a probe result means: true/false, or none when the probe could not tell (the caller then changes nothing). */
inline std::optional<bool> accessibilityFromProbe(const ProbeResult &result)
{
    if (!result.started || result.timedOut || result.crashed) return std::nullopt;
    return result.exitCode == 0;
}

/** The child side: exit code 0 when AXIsProcessTrusted() && CGPreflightPostEventAccess(), else 1. Prints nothing, opens nothing. */
int runAccessibilityProbe();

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
    /**
     * Whether Accessibility is allowed right now, asked in a way that notices a revocation while this process runs.
     * Asynchronous: \a done runs on the calling thread's event loop with none when the probe could not tell. The default
     * answers from check() (the fakes of the tests).
     */
    virtual void probeAccessibility(std::function<void(std::optional<bool>)> done) { done(check().accessibility); }
    /** Asks macOS for ONE permission: prompts the person at the Mac. Only for the grant run, one kind per run. */
    virtual void request(PermissionKind kind) = 0;
    static std::unique_ptr<Permissions> system();
};
}
