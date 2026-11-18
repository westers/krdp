// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include "VirtualHostTls.h"
#include "VirtualSessionLaunchPlan.h"

#include <QFileInfo>
#include <QHostAddress>
#include <QString>

namespace KRdp::BrokerStartupChecks
{
/** The listen address and TLS paths both brokers require: a numeric address and absolute, clean certificate and key paths. */
inline bool validAddressAndTlsPaths(const QString &address, const QString &certificate, const QString &key)
{
    return !QHostAddress(address).isNull() && VirtualSessionLaunchPlan::absoluteCleanPath(certificate) && VirtualSessionLaunchPlan::absoluteCleanPath(key);
}

/** The refusal both brokers print (exit 1) when their command line fails the checks above or the broker's own option checks. */
inline const char *invalidOptionsMessage(bool virtualHost)
{
    return virtualHost ? "Virtual host requires valid address, port, software encoding and absolute TLS paths"
                       : "Console host requires valid address, port, software encoding and absolute TLS paths";
}

/**
 * After the host certificate exists (ensureHostCertificate()): both files readable, and a matching PEM certificate with an unencrypted
 * private key. Prints the broker's refusal and returns false otherwise (the caller exits 1).
 */
inline bool tlsFilesUsable(bool virtualHost, const QString &certificate, const QString &key)
{
    const auto readable = [](const QString &path) {
        return VirtualSessionLaunchPlan::absoluteCleanPath(path) && QFileInfo(path).isFile() && QFileInfo(path).isReadable();
    };
    const char *host = virtualHost ? "Virtual host" : "Console host";
    if (!readable(certificate) || !readable(key)) {
        qCritical("%s requires readable absolute TLS files", host);
        return false;
    }
    if (!validVirtualHostTls(certificate, key)) {
        qCritical("%s requires a matching PEM certificate and unencrypted private key", host);
        return false;
    }
    return true;
}
}
