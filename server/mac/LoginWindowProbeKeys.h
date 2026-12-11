// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway probe for the login-window plan A; removed at the end of plan B.
// Pure logic of the type probe (no CoreGraphics, no IOKit): the variant names and the USB boot keyboard reports.
#pragma once

#include <QByteArray>
#include <QString>

namespace KRdp
{
/** The event paths `--lw-probe type` tries, one watched child each, in this order. */
inline const char *const *loginWindowTypeVariants(int *count)
{
    static const char *const variants[] = {"null", "combined", "pid", "iohid", "vhid"};
    *count = int(sizeof(variants) / sizeof(variants[0]));
    return variants;
}

inline bool isLoginWindowTypeVariant(const QString &name)
{
    int count = 0;
    const char *const *variants = loginWindowTypeVariants(&count);
    for (int i = 0; i < count; ++i) {
        if (name == QLatin1String(variants[i])) return true;
    }
    return false;
}

/** USB HID keyboard-page usages of the only keys the probe types (Return, Enter, Tab, Escape and modifiers are never sent). */
namespace UsbUsage
{
constexpr quint8 F = 0x09;
constexpr quint8 S = 0x16;
constexpr quint8 D = 0x07;
constexpr quint8 Delete = 0x2A; // "Backspace" in USB terms: the key the Mac calls Delete
}

/** Boot keyboard input report: 8 bytes, byte 0 modifiers (always 0), byte 1 reserved, bytes 2..7 pressed keys. */
inline QByteArray bootKeyboardReport(quint8 usage)
{
    QByteArray report(8, '\0');
    report[2] = char(usage);
    return report;
}

/** The report that releases every key: all zero. */
inline QByteArray bootKeyboardReleaseReport()
{
    return QByteArray(8, '\0');
}

/** Standard boot keyboard report descriptor (HID 1.11 appendix B.1): 8 modifier bits, 1 reserved byte, 5 LEDs out, 6 key codes. */
inline QByteArray bootKeyboardReportDescriptor()
{
    static const unsigned char bytes[] = {
        0x05, 0x01, // Usage Page (Generic Desktop)
        0x09, 0x06, // Usage (Keyboard)
        0xA1, 0x01, // Collection (Application)
        0x05, 0x07, //   Usage Page (Keyboard/Keypad)
        0x19, 0xE0, //   Usage Minimum (Left Control)
        0x29, 0xE7, //   Usage Maximum (Right GUI)
        0x15, 0x00, //   Logical Minimum (0)
        0x25, 0x01, //   Logical Maximum (1)
        0x75, 0x01, //   Report Size (1)
        0x95, 0x08, //   Report Count (8)
        0x81, 0x02, //   Input (Data, Variable, Absolute)   modifier byte
        0x95, 0x01, //   Report Count (1)
        0x75, 0x08, //   Report Size (8)
        0x81, 0x01, //   Input (Constant)                   reserved byte
        0x95, 0x05, //   Report Count (5)
        0x75, 0x01, //   Report Size (1)
        0x05, 0x08, //   Usage Page (LEDs)
        0x19, 0x01, //   Usage Minimum (Num Lock)
        0x29, 0x05, //   Usage Maximum (Kana)
        0x91, 0x02, //   Output (Data, Variable, Absolute)  LED report
        0x95, 0x01, //   Report Count (1)
        0x75, 0x03, //   Report Size (3)
        0x91, 0x01, //   Output (Constant)                  LED padding
        0x95, 0x06, //   Report Count (6)
        0x75, 0x08, //   Report Size (8)
        0x15, 0x00, //   Logical Minimum (0)
        0x25, 0x65, //   Logical Maximum (101)
        0x05, 0x07, //   Usage Page (Keyboard/Keypad)
        0x19, 0x00, //   Usage Minimum (0)
        0x29, 0x65, //   Usage Maximum (101)
        0x81, 0x00, //   Input (Data, Array)                six key codes
        0xC0, //       End Collection
    };
    return QByteArray(reinterpret_cast<const char *>(bytes), int(sizeof(bytes)));
}
}
