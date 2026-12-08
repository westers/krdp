// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

#include "platform/LinkStatistics.h"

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
        QVERIFY(info->rttUs > 0);
        client.abort();
        QCOMPARE(Platform::socketQueuedBytes(socket), qint64(-1));
        QVERIFY(!Platform::tcpInfo(socket));
    }
};

QTEST_GUILESS_MAIN(LinkStatisticsTest)
#include "LinkStatisticsTest.moc"
