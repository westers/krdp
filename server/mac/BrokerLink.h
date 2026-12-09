// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include <sys/types.h>

namespace KRdp::BrokerLink
{
/**
 * The worker's side of admission: connects to \a directory/worker.sock only when the directory and the socket
 * belong to \a brokerUid (root), nobody else can write to the directory, and the listening process runs as
 * \a brokerUid. Returns the connected descriptor, or -1 with \a error set.
 */
int connectToBroker(const QString &directory, uid_t brokerUid, QString *error);
}
