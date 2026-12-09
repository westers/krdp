// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "platform/LinkStatistics.h"
#ifdef Q_OS_MACOS
#include "platform/mac/LinkStatisticsMac.h"
#endif

using namespace KRdp;

class LinkStatisticsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void invalidSocketIsUnknown()
    {
        QCOMPARE(Platform::socketQueuedBytes(-1), qint64(-1));
        QVERIFY(!Platform::tcpInfo(-1));
    }

#ifdef Q_OS_MACOS
    void aSubMillisecondRoundTripIsUnknownNotInvented()
    {
        QCOMPARE(Platform::smoothedRttUs(0), qint64(0));
        QCOMPARE(Platform::smoothedRttUs(3), qint64(3000));
    }
#endif

    void connectedSocketReportsAndClosedOneDoesNot()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QTcpSocket client;
        client.connectToHost(QHostAddress::LocalHost, server.serverPort());
        QVERIFY(client.waitForConnected(2000));
        const qintptr socket = client.socketDescriptor();
        QVERIFY(Platform::socketQueuedBytes(socket) >= 0);
        const auto info = Platform::tcpInfo(socket);
        QVERIFY(info);
#ifdef Q_OS_MACOS
        QVERIFY(info->rttUs >= 0); // loopback is below macOS's 1 ms resolution: 0 = unknown, never invented
#else
        QVERIFY(info->rttUs > 0);
#endif
        client.abort();
        QCOMPARE(Platform::socketQueuedBytes(socket), qint64(-1));
        QVERIFY(!Platform::tcpInfo(socket));
    }
};

QTEST_GUILESS_MAIN(LinkStatisticsTest)
#include "LinkStatisticsTest.moc"
