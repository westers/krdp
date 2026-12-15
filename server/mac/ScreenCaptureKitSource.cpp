// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "ScreenCaptureKitSource.h"

#include <ApplicationServices/ApplicationServices.h>

#include "ScreenCaptureKitStream.h"

namespace KRdp
{
namespace
{
/** CoreGraphics calls this on the main thread's run loop, once before and once after every display change. */
void displayReconfigured(CGDirectDisplayID, CGDisplayChangeSummaryFlags flags, void *userInfo)
{
    if (flags & kCGDisplayBeginConfigurationFlag) return; // wait for the end of the change
    auto *supervisor = static_cast<CaptureSupervisor *>(userInfo);
    QMetaObject::invokeMethod(supervisor, &CaptureSupervisor::displayChanged, Qt::QueuedConnection);
}
}

ScreenCaptureKitSource::ScreenCaptureKitSource(QObject *parent)
    : QObject(parent)
    , m_supervisor([this] { return makeScreenCaptureKitStream(m_showsCursor); })
{
    CGDisplayRegisterReconfigurationCallback(displayReconfigured, &m_supervisor);
}

ScreenCaptureKitSource::~ScreenCaptureKitSource()
{
    CGDisplayRemoveReconfigurationCallback(displayReconfigured, &m_supervisor);
}

void ScreenCaptureKitSource::start(int frameRate, Frame frame, Failed failed)
{
    m_supervisor.start(frameRate, std::move(frame), std::move(failed));
}

void ScreenCaptureKitSource::stop()
{
    m_supervisor.stop();
}

void ScreenCaptureKitSource::resend()
{
    m_supervisor.resend();
}

void ScreenCaptureKitSource::setShowsCursor(bool shows)
{
    m_showsCursor = shows;
    m_supervisor.setShowsCursor(shows);
}
}
