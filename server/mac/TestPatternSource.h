// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QTimer>

#include "FrameSource.h"

namespace KRdp
{
/** A test card with a moving bar, 1920x1080 NV12. Proves login, admission, encode and display without any
 * screen recording permission. */
class TestPatternSource : public QObject, public FrameSource
{
    Q_OBJECT
public:
    explicit TestPatternSource(QSize size = QSize(1920, 1080));
    ~TestPatternSource() override;
    void start(int frameRate, Frame frame, Failed failed) override;
    void stop() override;

private:
    void deliver();

    QSize m_size;
    QTimer m_timer;
    Frame m_frame;
    CVPixelBufferPoolRef m_pool = nullptr;
    int m_step = 0;
};
}
