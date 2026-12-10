// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QObject>

#include <functional>
#include <utility>

namespace KRdp
{
/**
 * How a foreign thread (ScreenCaptureKit's queues) hands work to an object on the main thread without ever touching the
 * object after it is torn down. Shared by the object and every block that may outlive it (std::shared_ptr). post() takes the
 * mutex, so detach() cannot return while a post is in flight; after detach() nothing is posted any more. Work posted before the
 * detach runs on the owner's thread while the owner lives, and Qt drops it when the owner is destroyed first.
 */
class OwnerGate
{
public:
    explicit OwnerGate(QObject *owner)
        : m_owner(owner)
    {
    }
    /** From any thread. False (and nothing posted) once detached. */
    bool post(std::function<void()> work)
    {
        QMutexLocker lock(&m_mutex);
        if (!m_owner) return false;
        QMetaObject::invokeMethod(m_owner, std::move(work), Qt::QueuedConnection);
        return true;
    }
    /** Owner's thread, owner still alive, before it is destroyed. */
    void detach()
    {
        QMutexLocker lock(&m_mutex);
        m_owner = nullptr;
    }

private:
    QMutex m_mutex;
    QObject *m_owner;
};
}
