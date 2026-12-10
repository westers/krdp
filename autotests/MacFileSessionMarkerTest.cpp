// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

#include "FileSessionMarker.h"

using namespace KRdp;

namespace
{
mode_t modeOf(const QString &path)
{
    struct stat info{};
    return ::stat(QFile::encodeName(path).constData(), &info) == 0 ? mode_t(info.st_mode & 0777) : mode_t(-1);
}

/** A file written by hand, with the permissions given: the marker's own writer is not used, so the test controls every byte. */
void writeRaw(const QString &path, const QByteArray &bytes, QFileDevice::Permissions permissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(bytes);
    file.close();
    QVERIFY(file.setPermissions(permissions));
}

const QByteArray Magic = QByteArrayLiteral("farside-session-v1\n");
}

class MacFileSessionMarkerTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void noFileIsNoMarker()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(!marker.read().has_value());
    }

    void writeThenReadReturnsTheIdentity()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(marker.write(QByteArrayLiteral("boot=5 session=7")));
        QCOMPARE(marker.read().value_or(QByteArray("none")), QByteArrayLiteral("boot=5 session=7"));
    }

    void anEmptyIdentityIsStillAMarker()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(marker.write(QByteArray()));
        const auto read = marker.read();
        QVERIFY(read.has_value());
        QVERIFY(read->isEmpty());
    }

    void writeReplacesTheOldMarker()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        QVERIFY(marker.write(QByteArrayLiteral("first")));
        QVERIFY(marker.write(QByteArrayLiteral("second")));
        QCOMPARE(marker.read().value_or(QByteArray("none")), QByteArrayLiteral("second"));
        QVERIFY(!QFileInfo::exists(directory.filePath(QStringLiteral("Farside/session-open.tmp")))); // no temporary file is left
    }

    void clearRemovesTheMarkerAndIsQuietWhenThereIsNone()
    {
        QTemporaryDir directory;
        FileSessionMarker marker(directory.filePath(QStringLiteral("Farside/session-open")));
        marker.clear(); // nothing there yet
        QVERIFY(marker.write(QByteArrayLiteral("x")));
        marker.clear();
        QVERIFY(!marker.read().has_value());
        marker.clear();
    }

    void theFileAndItsFolderArePrivate()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        FileSessionMarker marker(path);
        QVERIFY(marker.write(QByteArrayLiteral("x")));
        QCOMPARE(modeOf(path), mode_t(0600));
        QCOMPARE(modeOf(directory.filePath(QStringLiteral("Farside"))), mode_t(0700));
    }

    void garbageIsNotAMarker()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        writeRaw(path, QByteArrayLiteral("hello"));
        QVERIFY(!FileSessionMarker(path).read().has_value());
    }

    void anOversizedFileIsNotAMarker()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        writeRaw(path, Magic + QByteArray(600, 'x'));
        QVERIFY(!FileSessionMarker(path).read().has_value());
    }

    void aFileOthersCanReadIsNotAMarker()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        writeRaw(path, Magic + QByteArrayLiteral("boot=5 session=7"), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        QVERIFY(!FileSessionMarker(path).read().has_value()); // a marker somebody else could have written or altered
    }

    void aSymlinkIsNeverFollowed()
    {
        QTemporaryDir directory;
        const QString target = directory.filePath(QStringLiteral("elsewhere"));
        writeRaw(target, Magic + QByteArrayLiteral("boot=1 session=1"));
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        QDir().mkpath(directory.filePath(QStringLiteral("Farside")));
        QVERIFY(QFile::link(target, path));
        FileSessionMarker marker(path);
        QVERIFY(!marker.read().has_value()); // not followed on read
        QVERIFY(marker.write(QByteArrayLiteral("boot=9 session=9")));
        QVERIFY(!QFileInfo(path).isSymLink()); // the link itself was replaced
        QFile untouched(target);
        QVERIFY(untouched.open(QIODevice::ReadOnly));
        QCOMPARE(untouched.readAll(), Magic + QByteArrayLiteral("boot=1 session=1")); // and what it pointed to was not written
    }

    void anOverlongIdentityIsRefused()
    {
        QTemporaryDir directory;
        const QString path = directory.filePath(QStringLiteral("Farside/session-open"));
        FileSessionMarker marker(path);
        QVERIFY(!marker.write(QByteArray(300, 'x')));
        QVERIFY(!QFileInfo::exists(path));
    }
};

QTEST_GUILESS_MAIN(MacFileSessionMarkerTest)
#include "MacFileSessionMarkerTest.moc"
