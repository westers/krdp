// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: BSD-2-Clause
#include <QTest>

#include <cmath>
#include <limits>

#include "MacCursorFeed.h"

using namespace KRdp::MacCursor;

namespace
{
RawCursor raw(int width, int height, int rowBytes, PixelFormat format, const QByteArray &fill)
{
    RawCursor cursor;
    cursor.size = QSize(width, height);
    cursor.rowBytes = rowBytes;
    cursor.format = format;
    cursor.hotspot = QPoint(1, 2);
    cursor.bytes = QByteArray(rowBytes * height, '\0');
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            cursor.bytes.replace(y * rowBytes + x * 4, 4, fill);
        }
    }
    return cursor;
}

QRgb pixel(const Shape &shape, int x, int y)
{
    return reinterpret_cast<const QRgb *>(shape.pixels.constData())[y * shape.size.width() + x];
}
}

class MacCursorConvertTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void straightRgba()
    {
        const auto shape = toShape(raw(3, 2, 12, {PixelFormat::Order::Rgba, false}, QByteArray("\x10\x20\x30\x80", 4)));
        QVERIFY(shape);
        QCOMPARE(shape->type, Shape::Type::Image);
        QCOMPARE(shape->size, QSize(3, 2));
        QCOMPARE(shape->pixels.size(), 3 * 2 * 4);
        QCOMPARE(pixel(*shape, 2, 1), qRgba(0x10, 0x20, 0x30, 0x80));
        QCOMPARE(shape->hotspot, QPoint(1, 1));
    }
    void premultipliedRgbaIsUnpremultiplied()
    {
        // Half transparent white is (128,128,128,128) premultiplied.
        const auto shape = toShape(raw(2, 2, 8, {PixelFormat::Order::Rgba, true}, QByteArray("\x80\x80\x80\x80", 4)));
        QVERIFY(shape);
        QCOMPARE(pixel(*shape, 0, 0), qRgba(255, 255, 255, 0x80));
    }
    void premultipliedTransparentStaysZero()
    {
        const auto shape = toShape(raw(2, 2, 8, {PixelFormat::Order::Rgba, true}, QByteArray(4, '\0')));
        QVERIFY(shape);
        QCOMPARE(pixel(*shape, 1, 1), qRgba(0, 0, 0, 0));
    }
    void premultipliedColourAboveAlphaIsClamped()
    {
        const auto shape = toShape(raw(1, 1, 4, {PixelFormat::Order::Rgba, true}, QByteArray("\xff\x10\x10\x20", 4)));
        QVERIFY(shape);
        QCOMPARE(qAlpha(pixel(*shape, 0, 0)), 0x20);
        QCOMPARE(qRed(pixel(*shape, 0, 0)), 255);
    }
    void bgraAndArgbOrders()
    {
        const auto bgra = toShape(raw(1, 1, 4, {PixelFormat::Order::Bgra, false}, QByteArray("\x30\x20\x10\xff", 4)));
        QVERIFY(bgra);
        QCOMPARE(pixel(*bgra, 0, 0), qRgba(0x10, 0x20, 0x30, 0xff));
        const auto argb = toShape(raw(1, 1, 4, {PixelFormat::Order::Argb, false}, QByteArray("\xff\x10\x20\x30", 4)));
        QVERIFY(argb);
        QCOMPARE(pixel(*argb, 0, 0), qRgba(0x10, 0x20, 0x30, 0xff));
    }
    void oddRowBytesAreSkipped()
    {
        // Rows are 20 bytes apart for 3 pixels (12 bytes): the padding must not leak into the picture.
        RawCursor cursor = raw(3, 2, 20, {PixelFormat::Order::Rgba, false}, QByteArray("\x01\x02\x03\xff", 4));
        cursor.bytes.replace(12, 8, QByteArray(8, '\x77'));
        cursor.bytes.replace(32, 8, QByteArray(8, '\x77'));
        const auto shape = toShape(cursor);
        QVERIFY(shape);
        QCOMPARE(shape->pixels.size(), 24);
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 3; ++x) QCOMPARE(pixel(*shape, x, y), qRgba(1, 2, 3, 255));
        }
    }
    void lastRowMayLackItsPadding()
    {
        RawCursor cursor = raw(3, 2, 20, {PixelFormat::Order::Rgba, false}, QByteArray("\x01\x02\x03\xff", 4));
        cursor.bytes.resize(20 + 12);
        QVERIFY(toShape(cursor));
    }
    void shortDataIsRefused()
    {
        RawCursor cursor = raw(3, 2, 12, {PixelFormat::Order::Rgba, false}, QByteArray(4, '\xff'));
        cursor.bytes.resize(cursor.bytes.size() - 1);
        QVERIFY(!toShape(cursor));
        QVERIFY(!toShape(raw(3, 2, 8, {PixelFormat::Order::Rgba, false}, QByteArray(4, '\xff')))); // row shorter than the pixels
        QVERIFY(!toShape(RawCursor{}));
        QVERIFY(!toShape(raw(0, 4, 0, {}, QByteArray(4, '\0'))));
    }
    void oversizedIsScaledDown()
    {
        RawCursor cursor = raw(800, 400, 3200, {PixelFormat::Order::Rgba, false}, QByteArray("\x10\x20\x30\xff", 4));
        cursor.hotspot = QPoint(400, 200);
        const auto shape = toShape(cursor);
        QVERIFY(shape);
        QCOMPARE(shape->type, Shape::Type::Image);
        QVERIFY(shape->size.width() <= Shape::MaxDimension);
        QVERIFY(shape->size.height() <= Shape::MaxDimension);
        QCOMPARE(shape->size, QSize(384, 192));
        QCOMPARE(shape->pixels.size(), 384 * 192 * 4);
        QCOMPARE(shape->hotspot, QPoint(192, 96));
        QCOMPARE(pixel(*shape, 100, 100), qRgba(0x10, 0x20, 0x30, 0xff));
    }
    void hotspotIsKeptInside()
    {
        RawCursor cursor = raw(4, 4, 16, {PixelFormat::Order::Rgba, false}, QByteArray(4, '\xff'));
        cursor.hotspot = QPoint(-3, 99);
        const auto shape = toShape(cursor);
        QVERIFY(shape);
        QCOMPARE(shape->hotspot, QPoint(0, 3));
    }
    void checkedIntRefusesWhatCannotBeAPixelCount()
    {
        QCOMPARE(detail::checkedInt(28.0), std::optional<int>(28));
        QCOMPARE(detail::checkedInt(0.0), std::optional<int>(0));
        QCOMPARE(detail::checkedInt(4096.0), std::optional<int>(4096));
        QVERIFY(!detail::checkedInt(std::nan("")));
        QVERIFY(!detail::checkedInt(std::numeric_limits<double>::infinity()));
        QVERIFY(!detail::checkedInt(-1.0));
        QVERIFY(!detail::checkedInt(4097.0));
        QVERIFY(!detail::checkedInt(1e300));
    }
    void shapeSurvivesTheWire()
    {
        const auto shape = toShape(raw(3, 2, 12, {PixelFormat::Order::Rgba, true}, QByteArray("\x40\x40\x40\x80", 4)));
        QVERIFY(shape);
        const auto record = KRdp::ConsoleWorkerWire::frame(*shape);
        KRdp::ConsoleWorkerWire::Deframer deframer;
        deframer.feed(record);
        const auto decoded = deframer.next();
        QVERIFY(decoded);
        QCOMPARE(KRdp::ConsoleWorkerWire::cursorShape(*decoded).value_or(Shape{}), *shape);
    }
};

QTEST_GUILESS_MAIN(MacCursorConvertTest)
#include "MacCursorConvertTest.moc"
