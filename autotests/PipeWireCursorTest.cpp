// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Linux only: the conversion from KPipeWire's cursor to the platform-neutral CursorSample.
#include <QTest>

#include "PipeWireSession.h"

using namespace KRdp;

class PipeWireCursorTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void cursorConversionKeepsVisibility()
    {
        PipeWireCursor cursor;
        cursor.position = QPoint(3, 4);
        cursor.hotspot = QPoint(1, 2);
        // Generic lambdas: the stock KPipeWire cursor has no `visible`, and stays visible.
        bool expected = true;
        [&expected](auto &c) {
            if constexpr (requires { c.visible; }) {
                c.visible = false;
                expected = false;
            }
        }(cursor);
        const CursorSample sample = toCursorSample(cursor);
        QCOMPARE(sample.position, QPoint(3, 4));
        QCOMPARE(sample.hotspot, QPoint(1, 2));
        QCOMPARE(sample.visible, expected);
        QVERIFY(sample.texture.isNull());
        QVERIFY(CursorSample{}.visible);
    }
};

QTEST_GUILESS_MAIN(PipeWireCursorTest)
#include "PipeWireCursorTest.moc"
