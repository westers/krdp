#pragma once
#include <QDebug>
#include <QProcessEnvironment>
#include <QStringList>

namespace Farside
{
inline void warnLegacyEnvironment()
{
    QStringList old;
    for (const QString &name : QProcessEnvironment::systemEnvironment().keys()) {
        // These two are still read by the Console worker's lock guard (consoleworker.cpp), so they are not "old".
        if (name == QLatin1String("KRDP_CONSOLE_LOCK_GREETER_FILE") || name == QLatin1String("KRDP_CONSOLE_LOCK_PROC_ROOT")) continue;
        if (name.startsWith(QStringLiteral("KRDP_"))) old.append(name);
    }
    if (!old.isEmpty()) qWarning().noquote() << "Old KRDP environment names are ignored; use FARSIDE_ instead:" << old.join(QStringLiteral(", "));
}
}
