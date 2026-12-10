// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "Permissions.h"

#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QProcess>
#include <QTimer>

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

int runAccessibilityProbe()
{
    return AXIsProcessTrusted() && CGPreflightPostEventAccess() ? 0 : 1;
}

namespace
{
class SystemPermissions final : public Permissions
{
public:
    PermissionState check() const override
    {
        const bool screen = CGPreflightScreenCaptureAccess();
        const bool ax = AXIsProcessTrusted();
        const bool postEvent = CGPreflightPostEventAccess();
        static qint64 lastLog = 0;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (now - lastLog >= 10) {
            lastLog = now;
            const int probe = *m_lastProbe; // -1 until a probe has answered
            qInfo().noquote() << QStringLiteral("Permissions: screen=%1 ax=%2 postEvent=%3 probe=%4")
                                     .arg(screen).arg(ax).arg(postEvent).arg(probe < 0 ? QStringLiteral("?") : QString::number(probe));
        }
        return {screen, ax && postEvent};
    }

    void probeAccessibility(std::function<void(std::optional<bool>)> done) override
    {
        auto *process = new QProcess;
        struct State {
            bool started = false;
            bool finished = false;
        };
        auto state = std::make_shared<State>();
        auto lastProbe = m_lastProbe;
        auto finish = [process, state, lastProbe, done = std::move(done)](const ProbeResult &result, const char *how) {
            if (state->finished) return;
            state->finished = true;
            const std::optional<bool> trusted = accessibilityFromProbe(result);
            if (trusted) *lastProbe = *trusted ? 1 : 0;
            else qWarning() << "Accessibility probe could not tell:" << how << "; treated as unchanged";
            process->deleteLater();
            done(trusted);
        };
        QObject::connect(process, &QProcess::started, process, [state] { state->started = true; });
        QObject::connect(process, &QProcess::finished, process, [state, finish](int code, QProcess::ExitStatus status) {
            finish({true, false, status == QProcess::CrashExit, code}, "the probe crashed");
        });
        QObject::connect(process, &QProcess::errorOccurred, process, [state, finish](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) finish({false, false, false, -1}, "the probe did not start");
        });
        QTimer::singleShot(ProbeTimeoutMs, process, [process, state, finish] {
            if (state->finished) return;
            process->kill();
            finish({state->started, true, false, -1}, "the probe timed out");
        });
        process->setStandardInputFile(QProcess::nullDevice());
        process->setStandardOutputFile(QProcess::nullDevice());
        process->setStandardErrorFile(QProcess::nullDevice());
        process->start(QCoreApplication::applicationFilePath(), {QString::fromLatin1(ProbeAccessibilityArgument)});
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

private:
    std::shared_ptr<int> m_lastProbe = std::make_shared<int>(-1);
};
}

std::unique_ptr<Permissions> Permissions::system()
{
    return std::make_unique<SystemPermissions>();
}
}
