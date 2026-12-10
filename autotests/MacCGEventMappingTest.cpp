// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include "CGEventMapping.h"

using namespace KRdp;

class MacCGEventMappingTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // A wrong drag type for one button would make dragging with that button silently do nothing.
    void leftRightAndOtherButtonsUseTheirOwnEventTypes()
    {
        QCOMPARE(int(CGEventMapping::mouseDown(0)), int(kCGEventLeftMouseDown));
        QCOMPARE(int(CGEventMapping::mouseUp(0)), int(kCGEventLeftMouseUp));
        QCOMPARE(int(CGEventMapping::mouseDrag(0)), int(kCGEventLeftMouseDragged));
        QCOMPARE(int(CGEventMapping::mouseDown(1)), int(kCGEventRightMouseDown));
        QCOMPARE(int(CGEventMapping::mouseUp(1)), int(kCGEventRightMouseUp));
        QCOMPARE(int(CGEventMapping::mouseDrag(1)), int(kCGEventRightMouseDragged));
        for (quint8 button : {quint8(2), quint8(3), quint8(4)}) {
            QCOMPARE(int(CGEventMapping::mouseDown(button)), int(kCGEventOtherMouseDown));
            QCOMPARE(int(CGEventMapping::mouseUp(button)), int(kCGEventOtherMouseUp));
            QCOMPARE(int(CGEventMapping::mouseDrag(button)), int(kCGEventOtherMouseDragged));
        }
    }

    void theCreateButtonArgumentAndTheButtonNumberFieldFollowTheButton()
    {
        QCOMPARE(int(CGEventMapping::createButton(0)), int(kCGMouseButtonLeft));
        QCOMPARE(int(CGEventMapping::createButton(1)), int(kCGMouseButtonRight));
        QCOMPARE(int(CGEventMapping::createButton(2)), int(kCGMouseButtonCenter));
        QCOMPARE(int(CGEventMapping::createButton(3)), int(kCGMouseButtonCenter)); // the real number goes in kCGMouseEventButtonNumber
        QVERIFY(!CGEventMapping::needsButtonNumber(0));
        QVERIFY(!CGEventMapping::needsButtonNumber(1));
        QVERIFY(CGEventMapping::needsButtonNumber(2));
        QVERIFY(CGEventMapping::needsButtonNumber(4));
    }

    // The words of a media key event (Ruling R15), the part that does not need AppKit. Whether macOS accepts the event is live only (G-B7).
    void aMediaKeyEventCarriesTheKeyTypeAndTheState()
    {
        QCOMPARE(CGEventMapping::MediaEventSubtype, short(8));
        QCOMPARE(CGEventMapping::mediaState(true), qint64(0xA00));
        QCOMPARE(CGEventMapping::mediaState(false), qint64(0xB00));
        QCOMPARE(CGEventMapping::mediaData1(7, true), qint64(0x70A00)); // mute, down
        QCOMPARE(CGEventMapping::mediaData1(0, false), qint64(0xB00)); // volume up, up
        QCOMPARE(CGEventMapping::mediaData1(16, true), qint64(0x100A00)); // play, down
    }

    // Typed text must never act as a shortcut: the text event's key code is only a placeholder, so Command and Control must not ride along.
    void aTextEventKeepsShiftOptionAndCapsButNotCommandOrControl()
    {
        const quint64 held = kCGEventFlagMaskCommand | kCGEventFlagMaskControl | kCGEventFlagMaskShift;
        QCOMPARE(CGEventMapping::textFlags(held), quint64(kCGEventFlagMaskShift));
        const quint64 more = held | kCGEventFlagMaskAlternate | kCGEventFlagMaskAlphaShift;
        QCOMPARE(CGEventMapping::textFlags(more), quint64(kCGEventFlagMaskShift | kCGEventFlagMaskAlternate | kCGEventFlagMaskAlphaShift));
        QCOMPARE(CGEventMapping::textFlags(0), quint64(0));
    }

    // Only the four modifier bits go into a media key event; Caps Lock and other bits stay out.
    void aMediaKeyEventCarriesOnlyTheFourModifierBits()
    {
        const quint64 all = kCGEventFlagMaskShift | kCGEventFlagMaskControl | kCGEventFlagMaskAlternate | kCGEventFlagMaskCommand;
        QCOMPARE(CGEventMapping::mediaModifierFlags(all | kCGEventFlagMaskAlphaShift | kCGEventFlagMaskNumericPad), all);
        QCOMPARE(CGEventMapping::mediaModifierFlags(kCGEventFlagMaskAlphaShift), quint64(0));
        QCOMPARE(CGEventMapping::mediaModifierFlags(kCGEventFlagMaskShift), quint64(kCGEventFlagMaskShift));
    }
};

QTEST_GUILESS_MAIN(MacCGEventMappingTest)
#include "MacCGEventMappingTest.moc"
