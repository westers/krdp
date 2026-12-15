// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacCursorSource.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <dlfcn.h>

#include <cstdlib>
#include <vector>

namespace KRdp::MacCursor
{
namespace
{
// The signatures of the private calls come from the spike of 2026-12-14 (evidence/2026-12-14-mac-cursor-spike): CGSInternal style,
// proven coherent on macOS 27.2.1, never guaranteed. Each is optional.
using ConnectionFn = int (*)(void);
using SeedFn = int (*)(void);
using SizeFn = int (*)(int connection, int *size);
using DataFn = int (*)(int connection, void *data, int *size, int *rowBytes, CGRect *rect, CGPoint *hotspot, int *depth, int *components, int *bitsPerComponent);

/** The largest cursor buffer taken from the window server. Real cursors are a few KB. */
constexpr int MaxCursorBytes = 8 << 20;

/**
 * What the private call hands out: 8 bit, four components, premultiplied, red first (checked against AppKit's rendering of the same
 * cursor by MacCursorReaderTest). One place, so a change after a macOS update is one line.
 */
constexpr PixelFormat PrivatePixelFormat{PixelFormat::Order::Rgba, true};

class PrivateReader final : public CursorReader
{
public:
    PrivateReader()
    {
        m_connectionFn = reinterpret_cast<ConnectionFn>(dlsym(RTLD_DEFAULT, "CGSMainConnectionID"));
        if (!m_connectionFn) m_connectionFn = reinterpret_cast<ConnectionFn>(dlsym(RTLD_DEFAULT, "_CGSDefaultConnection"));
        m_seedFn = reinterpret_cast<SeedFn>(dlsym(RTLD_DEFAULT, "CGSCurrentCursorSeed"));
        m_sizeFn = reinterpret_cast<SizeFn>(dlsym(RTLD_DEFAULT, "CGSGetGlobalCursorDataSize"));
        m_dataFn = reinterpret_cast<DataFn>(dlsym(RTLD_DEFAULT, "CGSGetGlobalCursorData"));
    }

    QString name() const override { return QStringLiteral("window server"); }

    std::optional<quint64> changeCounter() override
    {
        if (!m_seedFn) return std::nullopt;
        return quint64(quint32(m_seedFn()));
    }

    std::optional<bool> visible() override { return CGCursorIsVisible() != 0; }

    std::optional<RawCursor> read() override
    {
        if (!m_connectionFn || !m_sizeFn || !m_dataFn) return std::nullopt;
        const int connection = m_connectionFn();
        if (connection == 0) return std::nullopt;
        int size = 0;
        if (m_sizeFn(connection, &size) != 0 || size <= 0 || size > MaxCursorBytes) return std::nullopt;
        // The buffer is twice what the window server announced: the signature is not documented, so a short announcement must not overrun it.
        std::vector<unsigned char> buffer(size_t(size) * 2 + 4096, 0);
        int bytes = size, rowBytes = 0, depth = 0, components = 0, bitsPerComponent = 0;
        CGRect rect = CGRectZero;
        CGPoint hotspot = CGPointZero;
        if (m_dataFn(connection, buffer.data(), &bytes, &rowBytes, &rect, &hotspot, &depth, &components, &bitsPerComponent) != 0) return std::nullopt;
        if (components != 4 || bitsPerComponent != 8 || rowBytes < 4 || rowBytes % 4 != 0 || bytes < rowBytes || bytes > size) return std::nullopt;
        // The signature is a guess: numbers that cannot be sizes or positions make this read a failure, never an undefined cast.
        const auto checkedWidth = detail::checkedInt(rect.size.width);
        const auto checkedHeight = detail::checkedInt(rect.size.height);
        const auto hotX = detail::checkedInt(hotspot.x);
        const auto hotY = detail::checkedInt(hotspot.y);
        if (!checkedWidth || !checkedHeight || !hotX || !hotY) return std::nullopt;
        int width = *checkedWidth;
        int height = *checkedHeight;
        if (width <= 0 || width > rowBytes / 4) width = rowBytes / 4;
        if (height <= 0 || height > bytes / rowBytes) height = bytes / rowBytes;
        RawCursor cursor;
        cursor.size = QSize(width, height);
        cursor.rowBytes = rowBytes;
        cursor.bytes = QByteArray(reinterpret_cast<const char *>(buffer.data()), qsizetype(rowBytes) * height);
        cursor.hotspot = QPoint(*hotX, *hotY);
        cursor.format = PrivatePixelFormat;
        return cursor;
    }

private:
    ConnectionFn m_connectionFn = nullptr;
    SeedFn m_seedFn = nullptr;
    SizeFn m_sizeFn = nullptr;
    DataFn m_dataFn = nullptr;
};

class AppKitReader final : public CursorReader
{
public:
    QString name() const override { return QStringLiteral("AppKit"); }
    std::optional<quint64> changeCounter() override { return std::nullopt; } // no counter: the feed reads and compares pixels
    std::optional<bool> visible() override { return CGCursorIsVisible() != 0; }

    std::optional<RawCursor> read() override
    {
        // One autorelease pool per read: AppKit returns new objects every time and a long loop would otherwise grow without bound.
        @autoreleasepool {
            NSCursor *cursor = [NSCursor currentSystemCursor];
            NSImage *image = cursor.image;
            if (!cursor || !image) return std::nullopt;
            const int width = int(image.size.width);
            const int height = int(image.size.height);
            if (width <= 0 || height <= 0 || width > 1024 || height > 1024) return std::nullopt;
            NSRect rect = NSMakeRect(0, 0, width, height);
            CGImageRef cg = [image CGImageForProposedRect:&rect context:nil hints:nil];
            if (!cg) return std::nullopt;
            RawCursor out;
            out.size = QSize(width, height);
            out.rowBytes = width * 4;
            out.bytes = QByteArray(qsizetype(out.rowBytes) * height, '\0');
            CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
            CGContextRef context = CGBitmapContextCreate(out.bytes.data(), size_t(width), size_t(height), 8, size_t(out.rowBytes), space, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrderDefault);
            CGColorSpaceRelease(space);
            if (!context) return std::nullopt;
            CGContextDrawImage(context, CGRectMake(0, 0, width, height), cg);
            CGContextRelease(context);
            const auto hotX = detail::checkedInt(cursor.hotSpot.x);
            const auto hotY = detail::checkedInt(cursor.hotSpot.y);
            if (!hotX || !hotY) return std::nullopt;
            out.hotspot = QPoint(*hotX, *hotY);
            out.format = {PixelFormat::Order::Rgba, true};
            return out;
        }
    }
};
}

std::unique_ptr<CursorReader> makePrivateCursorReader()
{
    return std::make_unique<PrivateReader>();
}

std::unique_ptr<CursorReader> makeAppKitCursorReader()
{
    return std::make_unique<AppKitReader>();
}

std::unique_ptr<CursorReader> makeMacCursorReader()
{
    std::vector<std::unique_ptr<CursorReader>> readers;
    readers.push_back(makePrivateCursorReader());
    readers.push_back(makeAppKitCursorReader());
    return std::make_unique<FirstWorkingReader>(std::move(readers));
}
}
