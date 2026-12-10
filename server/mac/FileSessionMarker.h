// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QString>

#include "SessionMarker.h"

namespace KRdp
{
/**
 * The marker as a file (Ruling R5): `farside-session-v1\n` followed by the identity. Written through a temporary file and a
 * rename, mode 0600 in a folder it creates with mode 0700. Read with O_NOFOLLOW; a file that is not a regular file of this user
 * with no group or other permission bits, larger than 512 bytes, or without the first line is not a marker.
 */
class FileSessionMarker final : public SessionMarker
{
public:
    explicit FileSessionMarker(QString path);
    std::optional<QByteArray> read() const override;
    bool write(const QByteArray &identity) override;
    void clear() override;

private:
    QString m_path;
};
}
