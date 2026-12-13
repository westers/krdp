// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacInputEnvironment.h"

#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h> // TISCopyCurrentKeyboardLayoutInputSource, IsSecureEventInputEnabled
#import <Foundation/Foundation.h>

namespace KRdp
{
namespace
{
class MacInputEnvironment final : public InputEnvironment
{
public:
    explicit MacInputEnvironment(bool passwordEntry)
        : m_passwordEntry(passwordEntry)
    {
    }

    // Main thread only: the Text Input Sources calls belong on the main thread; the worker's input arrives on its main thread (the socket's
    // slot), as the spike's unlock probe did explicitly with dispatch_sync.
    InputContext context() const override
    {
        InputContext result;
        NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
        id lockedValue = session[@"CGSSessionScreenIsLocked"];
        result.locked = lockedFromSessionValue(session != nil, lockedValue != nil, [lockedValue boolValue]); // no session: locked
        if (m_passwordEntry) result.locked = true; // the login window: a password is typed
        result.usLayout = false; // an unknown layout counts as not U.S.: the safe answer at the lock screen
        if (TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource()) {
            NSString *identifier = (__bridge NSString *)TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
            if (identifier) result.usLayout = isUsLayoutId(QString::fromUtf8(identifier.UTF8String));
            CFRelease(source);
        }
        return result;
    }

    bool secureInputEnabled() const override { return IsSecureEventInputEnabled(); }

private:
    bool m_passwordEntry;
};
}

std::shared_ptr<const InputEnvironment> makeMacInputEnvironment(bool passwordEntry)
{
    return std::make_shared<MacInputEnvironment>(passwordEntry);
}
}
