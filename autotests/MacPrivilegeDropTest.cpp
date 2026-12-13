// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTest>

#include <cerrno>

#include "PrivilegeDrop.h"

using namespace KRdp;

namespace
{
/** A fake process: its ids, groups and which calls fail. */
struct Fake {
    uid_t uid = 0, euid = 0;
    gid_t gid = 0, egid = 0;
    std::vector<gid_t> groups = {0};
    int failAt = 0; ///< 1 setgroups, 2 setgid, 3 setuid-to-target
    bool canRegainRoot = false;
    bool dropped = false;
    uid_t target = 0;
    gid_t targetGid = 0;
    int calls = 0;

    PrivilegeCalls calls_()
    {
        PrivilegeCalls sys;
        sys.setgroupsTo = [this](gid_t g) { if (failAt == 1) return -1; groups = {g}; return 0; };
        sys.setgidTo = [this](gid_t g) { if (failAt == 2) return -1; gid = egid = g; return 0; };
        sys.setuidTo = [this](uid_t u) {
            if (u == 0 && dropped) { if (!canRegainRoot) return -1; uid = euid = 0; return 0; }
            if (failAt == 3) return -1;
            uid = euid = u;
            dropped = u != 0;
            return 0;
        };
        sys.seteuidTo = [this](uid_t u) { if (u == 0 && dropped && !canRegainRoot) return -1; euid = u; return 0; };
        sys.getuid = [this] { return uid; };
        sys.geteuid = [this] { return euid; };
        sys.getgid = [this] { return gid; };
        sys.getegid = [this] { return egid; };
        sys.groups = [this] { return groups; };
        sys.lastError = [] { return EPERM; };
        return sys;
    }
};
}

class MacPrivilegeDropTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aCleanDropIsVerified()
    {
        Fake fake;
        QStringList log;
        QCOMPARE(int(dropPrivileges(501, 20, fake.calls_(), [&log](const QString &l) { log << l; })), int(DropResult::Ok));
        QCOMPARE(fake.uid, uid_t(501));
        QCOMPARE(fake.groups, std::vector<gid_t>{20});
    }
    void eachFailingStepIsACallFailure()
    {
        for (int step = 1; step <= 3; ++step) {
            Fake fake;
            fake.failAt = step;
            QStringList log;
            QCOMPARE(int(dropPrivileges(501, 20, fake.calls_(), [&log](const QString &l) { log << l; })), int(DropResult::CallFailed));
        }
    }
    void aProcessThatCanRegainRootIsRefused()
    {
        Fake fake;
        fake.canRegainRoot = true;
        QStringList log;
        QCOMPARE(int(dropPrivileges(501, 20, fake.calls_(), [&log](const QString &l) { log << l; })), int(DropResult::NotVerified));
    }
    void anEffectiveUidThatDiffersIsRefused()
    {
        Fake fake;
        PrivilegeCalls sys = fake.calls_();
        sys.geteuid = [] { return uid_t(0); };
        QStringList log;
        QCOMPARE(int(dropPrivileges(501, 20, sys, [&log](const QString &l) { log << l; })), int(DropResult::NotVerified));
    }
    void aLeftoverSupplementaryGroupIsRefused()
    {
        Fake fake;
        PrivilegeCalls sys = fake.calls_();
        sys.groups = [] { return std::vector<gid_t>{20, 80}; };
        QStringList log;
        QCOMPARE(int(dropPrivileges(501, 20, sys, [&log](const QString &l) { log << l; })), int(DropResult::NotVerified));
        sys.groups = [] { return std::vector<gid_t>{}; };
        QCOMPARE(int(dropPrivileges(501, 20, sys, [&log](const QString &l) { log << l; })), int(DropResult::Ok)); // an empty list holds no access
        sys.groups = [] { return std::vector<gid_t>{80}; };
        QCOMPARE(int(dropPrivileges(501, 20, sys, [&log](const QString &l) { log << l; })), int(DropResult::NotVerified));
    }
    void groupListDecisionTable_data()
    {
        QTest::addColumn<unsigned>("uid");
        QTest::addColumn<QList<unsigned>>("groups");
        QTest::addColumn<bool>("accepted");
        using L = QList<unsigned>;
        QTest::newRow("exact") << 88u << L{88} << true;
        QTest::newRow("empty") << 88u << L{} << true;
        QTest::newRow("natural groups") << 88u << L{88, 12, 61, 100, 701} << true;
        QTest::newRow("contains wheel") << 88u << L{88, 0} << false;
        QTest::newRow("contains admin") << 88u << L{88, 80} << false;
        QTest::newRow("foreign gid") << 88u << L{88, 20} << false;
        QTest::newRow("target root") << 0u << L{0, 80, 20} << true;
    }
    void groupListDecisionTable()
    {
        QFETCH(unsigned, uid);
        QFETCH(QList<unsigned>, groups);
        QFETCH(bool, accepted);
        const std::vector<gid_t> members{88, 12, 61, 100, 701};
        std::vector<gid_t> list;
        for (unsigned g : groups) list.push_back(g);
        QCOMPARE(groupsAcceptable(uid, 88, list, members), accepted);
    }
    void theDropLogsStageReasonCountAndGids()
    {
        Fake fake;
        PrivilegeCalls sys = fake.calls_();
        sys.memberGroups = [](uid_t, gid_t) { return std::vector<gid_t>{88, 12}; };
        sys.groups = [] { return std::vector<gid_t>{88, 80}; };
        QStringList log;
        QCOMPARE(int(dropPrivileges(88, 88, sys, [&log](const QString &l) { log << l; })), int(DropResult::NotVerified));
        QVERIFY(log.last().contains(QStringLiteral("reason=groups")));
        QVERIFY(log.last().contains(QStringLiteral("group-count=2 gids=[88 80]")));
    }
    void aGidThatDiffersIsRefused()
    {
        Fake fake;
        PrivilegeCalls sys = fake.calls_();
        sys.getegid = [] { return gid_t(0); };
        QStringList log;
        QCOMPARE(int(dropPrivileges(501, 20, sys, [&log](const QString &l) { log << l; })), int(DropResult::NotVerified));
    }
    void aTargetOfRootSkipsTheRegainTest()
    {
        Fake fake;
        QStringList log;
        QCOMPARE(int(dropPrivileges(0, 0, fake.calls_(), [&log](const QString &l) { log << l; })), int(DropResult::Ok));
    }
};

QTEST_GUILESS_MAIN(MacPrivilegeDropTest)
#include "MacPrivilegeDropTest.moc"
