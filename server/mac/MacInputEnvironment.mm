// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacInputEnvironment.h"

namespace KRdp
{
namespace
{
// Task 15 only needs the library to link; Task 16 reads the real state.
class UnknownEnvironment final : public InputEnvironment
{
public:
    InputContext context() const override { return InputContext{true, false}; } // the safe answer: locked, not U.S.
    bool secureInputEnabled() const override { return false; }
};
}

std::shared_ptr<const InputEnvironment> makeMacInputEnvironment()
{
    return std::make_shared<UnknownEnvironment>();
}
}
