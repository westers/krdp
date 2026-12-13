// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The root processes (the broker, the login-window worker) must never search a folder outside their bundle for a Qt plug-in or
// library. The build bundles Qt, but the bundled Qt could still look under its baked-in Homebrew prefix or in a folder named by an
// environment variable. Defence in depth: qt.conf in the bundle, these calls at start-up, and a self-check the build test runs.
#pragma once

#include <cstdio>
#include <cstring>
#include <QCoreApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QString>
#include <QStringList>

namespace KRdp
{
/** Before QCoreApplication exists: the variables that add plug-in or library folders are dropped. */
inline void dropQtPluginEnvironment()
{
    static const char *const names[] = {"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QT_QPA_PLATFORMTHEME_PLUGIN_PATH", "QML_IMPORT_PATH",
                                        "QML2_IMPORT_PATH", "DYLD_LIBRARY_PATH", "DYLD_FRAMEWORK_PATH", "DYLD_INSERT_LIBRARIES", "GIO_EXTRA_MODULES", "GIO_MODULE_DIR"};
    for (const char *name : names) qunsetenv(name);
    // The bundled libcrypto still carries Homebrew's OPENSSLDIR, engine and module folders (user-writable, and openssl.cnf there can
    // name providers or engines to load). The default provider is built in, so none of it is needed: an empty config and root's
    // empty folders replace them, whatever the environment says.
    qputenv("OPENSSL_CONF", "/dev/null");
    qputenv("OPENSSL_MODULES", "/var/empty");
    qputenv("OPENSSL_ENGINES", "/var/empty");
}

/** After QCoreApplication exists, before any plug-in can load: the one folder Qt may search, inside the bundle (it need not exist). */
inline void pinQtLibraryPaths(const QString &relativeToExecutable)
{
    QCoreApplication::setLibraryPaths({QDir::cleanPath(QCoreApplication::applicationDirPath() + QLatin1Char('/') + relativeToExecutable)});
}

/** `--print-library-paths` (the build test): one line per folder Qt would search, then the plug-in folder qt.conf gives. Returns true when handled. */
inline bool printLibraryPathsIfAsked(int argc, char **argv)
{
    if (argc != 2 || std::strcmp(argv[1], "--print-library-paths") != 0) return false;
    for (const QString &path : QCoreApplication::libraryPaths()) std::printf("library-path %s\n", qPrintable(path));
    std::printf("plugins-path %s\n", qPrintable(QLibraryInfo::path(QLibraryInfo::PluginsPath)));
    for (const char *name : {"OPENSSL_CONF", "OPENSSL_MODULES", "OPENSSL_ENGINES"}) std::printf("env %s %s\n", name, qgetenv(name).constData());
    return true;
}
}
