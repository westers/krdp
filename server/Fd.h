// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <unistd.h>

namespace KRdp
{
/** Owns one file descriptor and closes it (if not negative) on destruction. Not copyable; `value` is the descriptor. */
struct Fd {
    int value = -1;
    explicit Fd(int descriptor = -1)
        : value(descriptor)
    {
    }
    ~Fd()
    {
        if (value >= 0) ::close(value);
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
};
}
