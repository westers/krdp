// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QFile>
#include <QString>

#include <cstring>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/** A really connected (listen/accept) pair of AF_UNIX stream sockets, so the kernel records peer credentials. */
struct LocalPair {
    int server = -1;
    int client = -1;

    explicit LocalPair(const QString &path)
    {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        const QByteArray encoded = QFile::encodeName(path);
        if (encoded.size() >= qsizetype(sizeof(address.sun_path))) return;
        std::memcpy(address.sun_path, encoded.constData(), size_t(encoded.size()) + 1);
        const int listener = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (::bind(listener, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0 && ::listen(listener, 1) == 0) {
            client = ::socket(AF_UNIX, SOCK_STREAM, 0);
            if (::connect(client, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0) {
                server = ::accept(listener, nullptr, nullptr);
            }
        }
        ::close(listener);
    }
    bool valid() const { return server >= 0 && client >= 0; }
};
