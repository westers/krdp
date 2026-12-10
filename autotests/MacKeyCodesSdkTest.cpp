// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <ApplicationServices/ApplicationServices.h>
#include <Carbon/Carbon.h> // kVK_*
#include <IOKit/hidsystem/ev_keymap.h> // NX_KEYTYPE_*

#include "MacKeymap.h"

using namespace KRdp;

class MacKeyCodesSdkTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // MacKeyCodes.def was written by hand from the Carbon list: every line must equal the SDK's constant of the same name.
    void everyKeyCodeEqualsTheSdkConstant()
    {
#define MACKEY(name, value) QCOMPARE(quint16(MacKeymap::Key::name), quint16(kVK_##name)); QCOMPARE(quint16(value), quint16(kVK_##name));
#include "MacKeyCodes.def"
#undef MACKEY
    }

    void theFlagBitsEqualTheSdkMasks()
    {
        QCOMPARE(MacKeymap::Flag::AlphaShift, quint64(kCGEventFlagMaskAlphaShift));
        QCOMPARE(MacKeymap::Flag::Shift, quint64(kCGEventFlagMaskShift));
        QCOMPARE(MacKeymap::Flag::Control, quint64(kCGEventFlagMaskControl));
        QCOMPARE(MacKeymap::Flag::Alternate, quint64(kCGEventFlagMaskAlternate));
        QCOMPARE(MacKeymap::Flag::Command, quint64(kCGEventFlagMaskCommand));
    }

    // The media keys are posted by these numbers (Ruling R15): a wrong one would change the wrong thing, such as brightness for volume.
    void theMediaKeyTypesEqualTheSdkValues()
    {
        QCOMPARE(int(MacKeymap::Media::SoundUp), int(NX_KEYTYPE_SOUND_UP));
        QCOMPARE(int(MacKeymap::Media::SoundDown), int(NX_KEYTYPE_SOUND_DOWN));
        QCOMPARE(int(MacKeymap::Media::BrightnessUp), int(NX_KEYTYPE_BRIGHTNESS_UP));
        QCOMPARE(int(MacKeymap::Media::BrightnessDown), int(NX_KEYTYPE_BRIGHTNESS_DOWN));
        QCOMPARE(int(MacKeymap::Media::Mute), int(NX_KEYTYPE_MUTE));
        QCOMPARE(int(MacKeymap::Media::Play), int(NX_KEYTYPE_PLAY));
        QCOMPARE(int(MacKeymap::Media::Next), int(NX_KEYTYPE_NEXT));
        QCOMPARE(int(MacKeymap::Media::Previous), int(NX_KEYTYPE_PREVIOUS));
    }
};

QTEST_GUILESS_MAIN(MacKeyCodesSdkTest)
#include "MacKeyCodesSdkTest.moc"
