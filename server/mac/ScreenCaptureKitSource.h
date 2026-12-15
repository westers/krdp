// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QObject>

#include <memory>

#include "CaptureSupervisor.h"
#include "FrameSource.h"

namespace KRdp
{
/** The Mac's main display through ScreenCaptureKit, kept running by a CaptureSupervisor. */
class ScreenCaptureKitSource : public QObject, public FrameSource
{
    Q_OBJECT
public:
    explicit ScreenCaptureKitSource(QObject *parent = nullptr);
    ~ScreenCaptureKitSource() override;
    void start(int frameRate, Frame frame, Failed failed) override;
    void stop() override;
    void resend() override;
    void setShowsCursor(bool shows) override;

private:
    bool m_showsCursor = true; ///< read when a stream is made, so a later stream follows a change too
    CaptureSupervisor m_supervisor;
};
}
