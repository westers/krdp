// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

#include "ConsoleSeat.h"
#include "LwprobeRoute.h" // lwprobe: removed in plan B

namespace KRdp::MacConsoleSeat
{
/** The synthetic session id of \a uid's desktop; the broker and the worker compute the same one. */
inline QString sessionId(quint32 uid)
{
    return QStringLiteral("console-%1").arg(uid);
}

/**
 * The console user as the seat list the broker understands: one active session, or none at the login window
 * (\a user empty or "loginwindow", or uid 0). With \a allowRootSeat (the login-window test route only) the login window is a root seat instead. The type field says "wayland" because that is what
 * ConsoleSeat::isPhysicalUser() asks for; it means "a graphical desktop".
 */
QList<ConsoleSeat::Session> sessionsFor(const QString &user, quint32 uid, bool allowRootSeat = LwprobeRoute::enabled()); // lwprobe: removed in plan B (the parameter)

/** Who owns the console now, asked once a second. */
class Watcher : public QObject
{
    Q_OBJECT
public:
    struct ConsoleUser {
        QString name;
        quint32 uid = 0;
    };
    using Query = std::function<ConsoleUser()>;

    explicit Watcher(QObject *parent = nullptr);
    Watcher(Query query, QObject *parent = nullptr);
    void start();
    void poll();

Q_SIGNALS:
    void sessionsChanged(const QList<KRdp::ConsoleSeat::Session> &sessions);

private:
    Query m_query;
    QTimer m_timer;
    QList<ConsoleSeat::Session> m_sessions;
    bool m_published = false;
};
}
