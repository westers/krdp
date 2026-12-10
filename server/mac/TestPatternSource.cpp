// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "TestPatternSource.h"

#include <cstring>

namespace KRdp
{
namespace
{
CFNumberRef number(int value)
{
    return CFNumberCreate(nullptr, kCFNumberIntType, &value);
}
}

TestPatternSource::TestPatternSource(QSize size)
    : m_size(size)
{
    connect(&m_timer, &QTimer::timeout, this, &TestPatternSource::deliver);
    CFNumberRef width = number(size.width());
    CFNumberRef height = number(size.height());
    CFNumberRef format = number(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
    CFDictionaryRef surface = CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const void *keys[] = {kCVPixelBufferWidthKey, kCVPixelBufferHeightKey, kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferIOSurfacePropertiesKey};
    const void *values[] = {width, height, format, surface};
    CFDictionaryRef attributes = CFDictionaryCreate(nullptr, keys, values, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CVPixelBufferPoolCreate(nullptr, nullptr, attributes, &m_pool);
    CFRelease(attributes);
    CFRelease(surface);
    CFRelease(format);
    CFRelease(height);
    CFRelease(width);
}

TestPatternSource::~TestPatternSource()
{
    if (m_pool) CVPixelBufferPoolRelease(m_pool);
}

void TestPatternSource::start(int frameRate, Frame frame, Failed failed)
{
    m_frame = std::move(frame);
    if (!m_pool) {
        if (failed) failed({Failure::Kind::Fatal, QStringLiteral("cannot create pixel buffers")});
        return;
    }
    m_timer.start(1000 / qBound(1, frameRate, 60));
}

void TestPatternSource::stop()
{
    m_timer.stop();
}

void TestPatternSource::deliver()
{
    CVPixelBufferRef buffer = nullptr;
    if (CVPixelBufferPoolCreatePixelBuffer(nullptr, m_pool, &buffer) != kCVReturnSuccess) return;
    CVPixelBufferLockBaseAddress(buffer, 0);
    auto *luma = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0));
    const size_t lumaStride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
    const int width = m_size.width();
    const int bar = (m_step++ * 8) % width;
    for (int y = 0; y < m_size.height(); ++y) {
        // Eight grey steps, then the bar on top.
        for (int x = 0; x < width; ++x) luma[y * lumaStride + x] = uint8_t(16 + (x * 8 / width) * 27);
        std::memset(luma + y * lumaStride + bar, 235, size_t(qMin(16, width - bar)));
    }
    auto *chroma = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 1));
    std::memset(chroma, 128, CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) * size_t(m_size.height() / 2));
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    if (m_frame) m_frame(buffer, Geometry{m_size, QRect(QPoint(0, 0), m_size), QStringLiteral("TestCard")});
    CVPixelBufferRelease(buffer);
}
}
