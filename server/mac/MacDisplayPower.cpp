// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacSystem.h"

#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/pwr_mgt/IOPMLib.h>

#include <QDebug>

namespace KRdp
{
namespace
{
/** The calls of the spike (`unlock.m`) and of Task 23's probe: the same assertions `caffeinate -d -u` takes, owned by the worker. */
class MacDisplayPower final : public DisplayPower
{
public:
    ~MacDisplayPower() override
    {
        releaseAwake();
    }

    bool wake() override
    {
        // The same id is passed again: macOS keeps one "user is active" assertion per id and refreshes it.
        return IOPMAssertionDeclareUserActivity(CFSTR("Farside remote session"), kIOPMUserActiveLocal, &m_activity) == kIOReturnSuccess;
    }

    bool holdAwake() override
    {
        if (m_display != kIOPMNullAssertionID) return true;
        if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleDisplaySleep, kIOPMAssertionLevelOn, CFSTR("Farside remote session"), &m_display)
            != kIOReturnSuccess) {
            m_display = kIOPMNullAssertionID;
            return false;
        }
        // The system stays awake as well. Best effort: the display hold is what the picture needs.
        if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn, CFSTR("Farside remote session"), &m_system)
            != kIOReturnSuccess) {
            m_system = kIOPMNullAssertionID;
            qWarning() << "Display wake: macOS refused the system-sleep hold; the display hold stands";
        }
        return true;
    }

    void releaseAwake() override
    {
        release(m_display);
        release(m_system);
        // The user-activity assertion stays listed by pmset (UserIsActive) until it is released, so it goes with the hold. A later
        // wake() passes the null id and gets a fresh one (IOPMLib.h: the id is only passed back to report continuous activity).
        release(m_activity);
    }

    std::optional<bool> displayAsleep() const override
    {
        // The main display's asleep flag follows the monitor; the online display count stays 1 while asleep (Task 23), so it is not used.
        return CGDisplayIsAsleep(CGMainDisplayID()) != 0;
    }

private:
    static void release(IOPMAssertionID &id)
    {
        if (id == kIOPMNullAssertionID) return;
        IOPMAssertionRelease(id);
        id = kIOPMNullAssertionID;
    }

    IOPMAssertionID m_activity = kIOPMNullAssertionID;
    IOPMAssertionID m_display = kIOPMNullAssertionID;
    IOPMAssertionID m_system = kIOPMNullAssertionID;
};
}

std::shared_ptr<DisplayPower> makeMacDisplayPower()
{
    return std::make_shared<MacDisplayPower>();
}
}
