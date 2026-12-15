// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: BSD-2-Clause
// Calls the real cursor readers once (macOS only). Nothing here moves, hides or shows the pointer; each read is either a coherent cursor or a
// clean "cannot read", never a crash. The printed lines say which one happened on this Mac.
#include <QTest>

#include <cmath>

#include "MacCursorSource.h"

using namespace KRdp::MacCursor;

namespace
{
double distance(const RawCursor &a, const RawCursor &b, PixelFormat::Order order)
{
    // Both images are compared as straight RGBA after the conversion with \a order applied to \a a.
    RawCursor first = a;
    first.format.order = order;
    const auto shapeA = toShape(first);
    const auto shapeB = toShape(b);
    if (!shapeA || !shapeB || shapeA->size != shapeB->size) return -1;
    double sum = 0;
    for (qsizetype i = 0; i < shapeA->pixels.size(); ++i) sum += std::abs(int(uchar(shapeA->pixels[i])) - int(uchar(shapeB->pixels[i])));
    return sum / double(shapeA->pixels.size());
}
}

class MacCursorReaderTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theCombinedReaderGivesACoherentCursorOrFailsCleanly()
    {
        const auto reader = makeMacCursorReader();
        const auto raw = reader->read();
        qInfo().noquote() << "combined reader:" << (raw ? QStringLiteral("a cursor from %1").arg(reader->name()) : QStringLiteral("cannot read"));
        if (!raw) return;
        const auto shape = toShape(*raw);
        QVERIFY(shape);
        QVERIFY(shape->size.width() > 0 && shape->size.width() <= Shape::MaxDimension);
        QVERIFY(shape->size.height() > 0 && shape->size.height() <= Shape::MaxDimension);
        QVERIFY(QRect(QPoint(0, 0), shape->size).contains(shape->hotspot));
        QCOMPARE(shape->pixels.size(), shape->size.width() * shape->size.height() * 4);
    }

    void theFeedStartsOnTheRealReader()
    {
        const auto reader = makeMacCursorReader();
        CursorFeed feed(*reader);
        const auto start = feed.start();
        qInfo().noquote() << start.logLine;
        QVERIFY(start.logLine.startsWith(QStringLiteral("Cursor: ")));
        if (start.clientDrawn) QVERIFY(feed.poll(0).has_value());
    }

    void thePrivateReaderIsCoherentAndItsPixelFormatMatchesAppKit()
    {
        const auto privateReader = makePrivateCursorReader();
        const auto appKitReader = makeAppKitCursorReader();
        const auto seedBefore = privateReader->changeCounter();
        const auto priv = privateReader->read();
        qInfo().noquote() << "private reader seed:" << (seedBefore ? QString::number(*seedBefore) : QStringLiteral("none"));
        if (!priv) {
            qInfo() << "private reader: cannot read (a clean failure)";
            return;
        }
        qInfo().noquote() << "private reader image:" << priv->size.width() << "x" << priv->size.height() << "rowBytes" << priv->rowBytes << "hotspot"
                          << priv->hotspot.x() << priv->hotspot.y();
        QVERIFY(toShape(*priv));
        // Premultiplied data never has a colour above its alpha (the invariant that tells alpha from colour and premultiplied from straight).
        int aboveAlpha = 0, partial = 0;
        for (int y = 0; y < priv->size.height(); ++y) {
            for (int x = 0; x < priv->size.width(); ++x) {
                const auto *p = reinterpret_cast<const uchar *>(priv->bytes.constData()) + y * priv->rowBytes + x * 4;
                if (p[0] > p[3] || p[1] > p[3] || p[2] > p[3]) ++aboveAlpha;
                if (p[3] > 0 && p[3] < 255) ++partial;
            }
        }
        qInfo().noquote() << "private reader: pixels with a colour above alpha (last byte):" << aboveAlpha << "partly transparent pixels:" << partial;
        if (partial > 0) QCOMPARE(aboveAlpha, 0);

        const auto seedAfter = privateReader->changeCounter();
        const auto kit = appKitReader->read();
        if (!kit || seedBefore != seedAfter) {
            qInfo() << "AppKit comparison skipped:" << (kit ? "the cursor changed between the reads" : "AppKit cannot read");
            return;
        }
        qInfo().noquote() << "AppKit image:" << kit->size.width() << "x" << kit->size.height();
        const double rgba = distance(*priv, *kit, PixelFormat::Order::Rgba);
        const double bgra = distance(*priv, *kit, PixelFormat::Order::Bgra);
        const double argb = distance(*priv, *kit, PixelFormat::Order::Argb);
        qInfo().noquote() << "mean byte difference to AppKit, rgba:" << rgba << "bgra:" << bgra << "argb:" << argb << "(the configured format is rgba, premultiplied)";
        if (rgba < 0) return; // sizes differ: nothing to compare
        QVERIFY2(rgba <= bgra + 0.01 && rgba <= argb + 0.01, "the private call's pixel layout is not the configured one");
        QVERIFY2(rgba < 12.0, "the private call's pixels do not match AppKit's rendering of the same cursor");
    }

    void theAppKitReaderGivesACursorOrFailsCleanly()
    {
        const auto reader = makeAppKitCursorReader();
        const auto raw = reader->read();
        qInfo().noquote() << "AppKit reader:" << (raw ? QStringLiteral("a cursor %1x%2").arg(raw->size.width()).arg(raw->size.height()) : QStringLiteral("cannot read (a clean failure)"));
        if (raw) QVERIFY(toShape(*raw));
        QVERIFY(!reader->changeCounter());
    }

    void manyAppKitReadsDoNotGrowWithoutBound()
    {
        const auto reader = makeAppKitCursorReader();
        // The autorelease pool per read keeps this loop flat; memory itself is checked by hand (RSS before and after).
        int good = 0;
        for (int i = 0; i < 300; ++i) {
            if (const auto raw = reader->read()) {
                QVERIFY(toShape(*raw));
                ++good;
            }
        }
        QVERIFY2(good == 0 || good == 300, "AppKit reads must not flip between working and failing without a cursor change");
    }
};

QTEST_GUILESS_MAIN(MacCursorReaderTest)
#include "MacCursorReaderTest.moc"
