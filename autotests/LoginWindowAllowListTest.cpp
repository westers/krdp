// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "LoginWindowAllowList.h"

using namespace KRdp::LoginWindowAllowList;

class LoginWindowAllowListTest : public QObject
{
    Q_OBJECT
    static UidLookup lookup()
    {
        return [](const QString &name) -> std::optional<quint32> {
            if (name == QLatin1String("steve")) return 501;
            if (name == QLatin1String("Anna.B")) return 502;
            if (name == QLatin1String("root")) return 0;
            return std::nullopt;
        };
    }
    /** A clock the test moves by hand; each Source starts a whole cache period after the last read. */
    struct FakeClock {
        qint64 now = 1000000;
        Clock clock() { return [this] { return now; }; }
        void pass() { now += Source::CacheMs; }
    };
    static QString write(QTemporaryDir &dir, const QByteArray &text, mode_t mode = 0644)
    {
        const QString path = dir.filePath(QStringLiteral("users"));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return {};
        file.write(text);
        file.close();
        ::chmod(QFile::encodeName(path).constData(), mode);
        return path;
    }

private Q_SLOTS:
    void namesAreMacShortNames_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("valid");
        QTest::newRow("plain") << "steve" << true;
        QTest::newRow("dot and capital") << "Anna.B" << true;
        QTest::newRow("underscore start") << "_svc" << true;
        QTest::newRow("empty") << "" << false;
        QTest::newRow("space") << "a b" << false;
        QTest::newRow("slash") << "a/b" << false;
        QTest::newRow("leading dash") << "-x" << false;
        QTest::newRow("markup") << "a<b" << false;
        QTest::newRow("32 characters") << QString(32, QLatin1Char('a')) << false;
        QTest::newRow("31 characters") << QString(31, QLatin1Char('a')) << true;
    }
    void namesAreMacShortNames()
    {
        QFETCH(QString, name);
        QFETCH(bool, valid);
        QCOMPARE(validAccountName(name), valid);
    }

    void parseKeepsNamesSkipsCommentsAndCountsRejects()
    {
        const auto parsed = parse("# who may sign in\n\nsteve\n  Anna.B  \nbad name\n# steve again\nroot\n");
        QCOMPARE(parsed.names, (QStringList{QStringLiteral("steve"), QStringLiteral("Anna.B"), QStringLiteral("root")}));
        QCOMPARE(parsed.rejected, 1);
    }

    void resolveNeverReturnsRootOrUnknownAccounts()
    {
        const auto uids = resolve({QStringLiteral("steve"), QStringLiteral("root"), QStringLiteral("nobody-here")}, lookup());
        QCOMPARE(uids, (QSet<quint32>{501}));
    }

    void fileChecks_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<int>("owner");
        QTest::addColumn<int>("size");
        QTest::addColumn<int>("expected");
        QTest::newRow("good") << int(S_IFREG | 0644) << 0 << 40 << int(FileProblem::None);
        QTest::newRow("directory") << int(S_IFDIR | 0755) << 0 << 40 << int(FileProblem::NotRegular);
        QTest::newRow("symlink") << int(S_IFLNK | 0777) << 0 << 40 << int(FileProblem::NotRegular);
        QTest::newRow("owned by a user") << int(S_IFREG | 0644) << 501 << 40 << int(FileProblem::NotOwnedByRoot);
        QTest::newRow("group writable") << int(S_IFREG | 0664) << 0 << 40 << int(FileProblem::WritableByOthers);
        QTest::newRow("world writable") << int(S_IFREG | 0646) << 0 << 40 << int(FileProblem::WritableByOthers);
        QTest::newRow("too large") << int(S_IFREG | 0644) << 0 << 100000 << int(FileProblem::TooLarge);
    }
    void fileChecks()
    {
        QFETCH(int, mode);
        QFETCH(int, owner);
        QFETCH(int, size);
        QFETCH(int, expected);
        QCOMPARE(int(checkFile(mode_t(mode), uid_t(owner), off_t(size), 0)), expected);
    }

    void aSafeFileAdmitsItsAccountsAndAnUnsafeOneAdmitsNobody()
    {
        QTemporaryDir dir;
        const uid_t me = ::getuid();
        const QString good = write(dir, "steve\nAnna.B\n");
        Source source(good, lookup(), me); // the test owns the file; the product requires root
        QCOMPARE(source.uids(), (QSet<quint32>{501, 502}));
        QCOMPARE(source.problem(), FileProblem::None);
        Source otherOwner(good, lookup(), me + 1); // owner check: the file is not owned by the required account
        QVERIFY(otherOwner.uids().isEmpty());
        QCOMPARE(otherOwner.problem(), FileProblem::NotOwnedByRoot);
        ::chmod(QFile::encodeName(good).constData(), 0666);
        Source open(good, lookup(), me);
        QVERIFY(open.uids().isEmpty());
        QCOMPARE(open.problem(), FileProblem::WritableByOthers);
        Source missing(dir.filePath(QStringLiteral("nothing")), lookup(), me);
        QVERIFY(missing.uids().isEmpty());
        QCOMPARE(missing.problem(), FileProblem::Missing);
    }

    void aSymlinkIsNeverFollowed()
    {
        QTemporaryDir dir;
        const QString target = write(dir, "steve\n");
        const QString link = dir.filePath(QStringLiteral("link"));
        QVERIFY(QFile::link(target, link));
        Source source(link, lookup(), ::getuid());
        QVERIFY(source.uids().isEmpty());
        QVERIFY(source.problem() != FileProblem::None);
    }

    void aChangedFileIsReadAgain()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        FakeClock clock;
        Source source(path, lookup(), ::getuid(), clock.clock());
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        write(dir, "steve\nAnna.B\n");
        clock.pass();
        QCOMPARE(source.uids(), (QSet<quint32>{501, 502}));
        write(dir, "");
        clock.pass();
        QVERIFY(source.uids().isEmpty()); // an empty file admits nobody
    }

    void aSameSizeChangeWithANewMtimeIsReadAgain()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        FakeClock clock;
        Source source(path, lookup(), ::getuid(), clock.clock());
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        write(dir, "Anna.B"); // same size (6 bytes), other account
        const QByteArray encoded = QFile::encodeName(path);
        struct timespec times[2] = {{1000000000, 0}, {1000000001, 0}};
        QCOMPARE(::utimensat(AT_FDCWD, encoded.constData(), times, 0), 0);
        clock.pass();
        QCOMPARE(source.uids(), (QSet<quint32>{502}));
    }

    void namesAreResolvedOnceInsideTheCacheWindowAndAgainAfterIt()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        quint32 uid = 501;
        int lookups = 0;
        FakeClock clock;
        Source source(path, [&uid, &lookups](const QString &) -> std::optional<quint32> { ++lookups; return uid; }, ::getuid(), clock.clock());
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        QCOMPARE(lookups, 1);
        uid = 777; // the account was deleted and its name taken by another uid
        clock.now += Source::CacheMs - 1;
        QCOMPARE(source.uids(), (QSet<quint32>{501})); // still inside the window: no new lookup
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        QCOMPARE(lookups, 1);
        clock.now += 1;
        QCOMPARE(source.uids(), (QSet<quint32>{777}));
        QCOMPARE(lookups, 2);
        uid = 0; // now root: never admitted
        clock.pass();
        QVERIFY(source.uids().isEmpty());
    }

    void theFileIsNotOpenedAgainInsideTheCacheWindow()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        FakeClock clock;
        Source source(path, lookup(), ::getuid(), clock.clock());
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        write(dir, "Anna.B\n");
        QCOMPARE(source.uids(), (QSet<quint32>{501})); // the cache answers
        clock.pass();
        QCOMPARE(source.uids(), (QSet<quint32>{502}));
    }

    void rejectedLinesAreCountedWithTheirNumbersAndNeverTheirContent()
    {
        const auto parsed = parse("steve\nbad name\n# c\nalso/bad\nAnna.B\n");
        QCOMPARE(parsed.rejected, 2);
        QCOMPARE(parsed.rejectedLines, (QList<int>{2, 4}));
    }

    void rejectedLinesAreLoggedOncePerFileChange()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve # mine\nAnna.B\nsecret value\n");
        FakeClock clock;
        Source source(path, lookup(), ::getuid(), clock.clock());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("2 line\\(s\\) not understood.*1,3$")));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("1 account")));
        QCOMPARE(source.uids(), (QSet<quint32>{502}));
        clock.pass();
        QCOMPARE(source.uids(), (QSet<quint32>{502})); // unchanged file: no second warning (an unexpected message would fail the test)
        write(dir, "steve\nAnna.B\nx y\n");
        clock.pass();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("1 line\\(s\\) not understood.*3$")));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral("2 account")));
        QCOMPARE(source.uids(), (QSet<quint32>{501, 502}));
    }

    void aFifoInPlaceOfTheFileIsRefusedWithoutBlocking()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("users"));
        QCOMPARE(::mkfifo(QFile::encodeName(path).constData(), 0644), 0);
        Source source(path, lookup(), ::getuid());
        QVERIFY(source.uids().isEmpty()); // an open without O_NONBLOCK would hang here
        QCOMPARE(source.problem(), FileProblem::NotRegular);
    }

    void aHardLinkedFileIsRefused()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        QCOMPARE(::link(QFile::encodeName(path).constData(), QFile::encodeName(dir.filePath(QStringLiteral("other"))).constData()), 0);
        Source source(path, lookup(), ::getuid());
        QVERIFY(source.uids().isEmpty());
        QCOMPARE(source.problem(), FileProblem::HardLinked);
    }

    void aGroupWritableFolderIsRefused()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        QCOMPARE(::chmod(QFile::encodeName(dir.path()).constData(), 0770), 0);
        Source source(path, lookup(), ::getuid());
        QVERIFY(source.uids().isEmpty());
        QCOMPARE(source.problem(), FileProblem::ParentWritableByOthers);
    }

    void aFolderOwnedByAnotherAccountIsRefused()
    {
        QTemporaryDir dir;
        const QString path = write(dir, "steve\n");
        Source source(path, lookup(), ::getuid()); // the file is ours
        QCOMPARE(source.uids(), (QSet<quint32>{501}));
        QCOMPARE(int(checkParent(S_IFDIR | 0755, 501, 0)), int(FileProblem::ParentNotOwnedByRoot));
        QCOMPARE(int(checkParent(S_IFLNK | 0777, 0, 0)), int(FileProblem::ParentNotAFolder));
        QCOMPARE(int(checkParent(S_IFDIR | 0757, 0, 0)), int(FileProblem::ParentWritableByOthers));
        QCOMPARE(int(checkParent(S_IFDIR | 0755, 0, 0)), int(FileProblem::None));
    }

    void aFolderThatIsALinkIsRefused()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("real")));
        const QString realFile = dir.filePath(QStringLiteral("real/users"));
        QFile f(realFile);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("steve\n");
        f.close();
        ::chmod(QFile::encodeName(realFile).constData(), 0644);
        QVERIFY(QFile::link(dir.filePath(QStringLiteral("real")), dir.filePath(QStringLiteral("folder"))));
        Source source(dir.filePath(QStringLiteral("folder/users")), lookup(), ::getuid());
        QVERIFY(source.uids().isEmpty());
        QCOMPARE(source.problem(), FileProblem::ParentNotAFolder);
    }

    void everyProblemHasItsOwnReasonText()
    {
        QSet<QString> texts;
        for (int i = int(FileProblem::Missing); i <= int(FileProblem::ParentUnreadable); ++i) texts.insert(describe(FileProblem(i)));
        QCOMPARE(texts.size(), int(FileProblem::ParentUnreadable) - int(FileProblem::Missing) + 1);
    }
};

QTEST_GUILESS_MAIN(LoginWindowAllowListTest)
#include "LoginWindowAllowListTest.moc"
