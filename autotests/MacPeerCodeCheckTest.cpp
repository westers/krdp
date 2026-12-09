// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

#include "LocalPair.h"
#include "PeerCodeCheck.h"

using namespace KRdp;

class MacPeerCodeCheckTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void thePeerIsReadFromTheKernel()
    {
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = PeerCodeCheck::peerOf(pair.server);
        QVERIFY(peer);
        QCOMPARE(peer->uid, ::getuid());
        QCOMPARE(peer->pid, ::getpid());
        QVERIFY(!peer->auditToken.isEmpty());
        ::close(pair.server);
        ::close(pair.client);
    }

    void onlyTheReferenceProgramMatches()
    {
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = PeerCodeCheck::peerOf(pair.server);
        QVERIFY(peer);
        QString error;
        QVERIFY2(PeerCodeCheck::matches(*peer, QCoreApplication::applicationFilePath(), false, &error), qPrintable(error));
        QVERIFY(!PeerCodeCheck::matches(*peer, QStringLiteral("/bin/ls"), false, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!PeerCodeCheck::matches(*peer, directory.filePath(QStringLiteral("missing")), false, &error));
        // This test binary is only linker-signed: the hardened-runtime requirement must refuse it.
        QVERIFY(!PeerCodeCheck::matches(*peer, QCoreApplication::applicationFilePath(), true, &error));
        QVERIFY(error.contains(QStringLiteral("hardened")));
        ::close(pair.server);
        ::close(pair.client);
    }

    // This test binary is only linker-signed (ad hoc): its requirement is its exact hash.
    void anAdHocProgramsRequirementIsItsHash()
    {
        QString error;
        const QString requirement = PeerCodeCheck::designatedRequirement(QCoreApplication::applicationFilePath(), &error);
        QVERIFY2(!requirement.isEmpty(), qPrintable(error));
        QVERIFY2(requirement.contains(QStringLiteral("cdhash")), qPrintable(requirement));
        QVERIFY(PeerCodeCheck::designatedRequirement(QStringLiteral("/nonexistent/program"), &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void aStaticCheckComparesAProgramWithAReference()
    {
        QString error;
        const QString self = QCoreApplication::applicationFilePath();
        QVERIFY2(PeerCodeCheck::staticMatches(self, self, &error), qPrintable(error));
        QVERIFY(!PeerCodeCheck::staticMatches(QStringLiteral("/bin/ls"), self, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!PeerCodeCheck::staticMatches(self, QStringLiteral("/nonexistent/program"), &error));
    }

    void notASocketHasNoPeer()
    {
        QVERIFY(!PeerCodeCheck::peerOf(-1));
    }
};

QTEST_GUILESS_MAIN(MacPeerCodeCheckTest)
#include "MacPeerCodeCheckTest.moc"
