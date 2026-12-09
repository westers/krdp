// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

#include "LocalPair.h"
#include "PeerCodeCheck.h"

using namespace KRdp;

/// This executable is re-signed ad hoc with the hardened runtime after it is linked (MacTests.cmake), which is the
/// only way to see the positive answer of the hardened-runtime requirement without a signing identity.
class MacPeerCodeCheckHardenedTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void aHardenedRuntimeProgramSatisfiesTheRequirement()
    {
        QTemporaryDir directory;
        LocalPair pair(directory.filePath(QStringLiteral("s")));
        QVERIFY(pair.valid());
        const auto peer = PeerCodeCheck::peerOf(pair.server);
        QVERIFY(peer);
        QString error;
        QVERIFY2(PeerCodeCheck::matches(*peer, QCoreApplication::applicationFilePath(), true, &error), qPrintable(error));
        QVERIFY2(PeerCodeCheck::matches(*peer, QCoreApplication::applicationFilePath(), false, &error), qPrintable(error));
        // Hardened or not, it is still not the program at another path.
        QVERIFY(!PeerCodeCheck::matches(*peer, QStringLiteral("/bin/ls"), true, &error));
        ::close(pair.server);
        ::close(pair.client);
    }
};

QTEST_GUILESS_MAIN(MacPeerCodeCheckHardenedTest)
#include "MacPeerCodeCheckHardenedTest.moc"
