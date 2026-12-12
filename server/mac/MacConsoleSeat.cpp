// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "MacConsoleSeat.h"

#include "LoginWindowSeat.h"

#include <CoreFoundation/CoreFoundation.h>
#include <SystemConfiguration/SystemConfiguration.h>

namespace KRdp::MacConsoleSeat
{
namespace
{
Watcher::ConsoleUser systemConsoleUser()
{
    uid_t uid = 0;
    gid_t gid = 0;
    CFStringRef name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, &gid);
    Watcher::ConsoleUser result;
    if (name) {
        result.name = QString::fromCFString(name);
        result.uid = uid;
        CFRelease(name);
    }
    return result;
}
}

QList<ConsoleSeat::Session> sessionsFor(const QString &user, quint32 uid)
{
    const bool nobody = user.isEmpty() || user == QLatin1String("loginwindow");
    ConsoleSeat::Session session;
    session.seat = QStringLiteral("seat0");
    session.type = QStringLiteral("wayland");
    session.sessionClass = QStringLiteral("user");
    session.state = QStringLiteral("active");
    session.active = true;
    if (nobody) {
        if (uid != 0) {
            return {}; // no name but a user id: unclear, refused
        }
        session.id = LoginWindowSeat::sessionId();
        session.user = QStringLiteral("loginwindow");
        session.uid = 0;
        session.loginWindow = true;
        return {session};
    }
    if (uid == 0) {
        return {}; // a named root user is nobody's desktop
    }
    session.id = sessionId(uid);
    session.user = user;
    session.uid = uid;
    return {session};
}

Watcher::Watcher(QObject *parent)
    : Watcher(systemConsoleUser, parent)
{
}

Watcher::Watcher(Query query, QObject *parent)
    : QObject(parent)
    , m_query(std::move(query))
{
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &Watcher::poll);
}

void Watcher::start()
{
    poll();
    m_timer.start();
}

void Watcher::poll()
{
    const auto user = m_query();
    const auto sessions = sessionsFor(user.name, user.uid);
    if (m_published && sessions == m_sessions) {
        return;
    }
    m_published = true;
    m_sessions = sessions;
    Q_EMIT sessionsChanged(m_sessions);
}
}
