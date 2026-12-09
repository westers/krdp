// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

#include <sys/types.h>

namespace KRdp::PeerCodeCheck
{
/** The process at the other end of a connected local socket, as the kernel reports it. */
struct Peer {
    uid_t uid = 0;
    pid_t pid = 0;
    QByteArray auditToken; ///< identifies this very process, not a later one with the same pid
};

std::optional<Peer> peerOf(int socket);

/**
 * True when the running code of \a peer satisfies the designated requirement of the signed code at
 * \a referencePath and, when \a requireHardenedRuntime, runs with the hardened runtime (which ignores
 * DYLD_ environment variables). False with \a error set otherwise.
 */
bool matches(const Peer &peer, const QString &referencePath, bool requireHardenedRuntime, QString *error);

/** The designated requirement of the signed code at \a path, as text. Empty, with \a error set, when unsigned or unreadable. */
QString designatedRequirement(const QString &path, QString *error);

/** True when the code at \a candidatePath satisfies the designated requirement of the code at \a referencePath (a static check of the files). */
bool staticMatches(const QString &candidatePath, const QString &referencePath, QString *error);
}
