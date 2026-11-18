// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

// OPT-084: the address and TLS checks that both brokers (consolehost.cpp, virtualhost.cpp) share.

#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include "BrokerStartupChecks.h"

using namespace KRdp;
using namespace Qt::StringLiterals;

class BrokerStartupChecksTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void addressAndTlsPathsMustBeNumericAbsoluteAndClean_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<QString>("certificate");
        QTest::addColumn<QString>("key");
        QTest::addColumn<bool>("valid");
        QTest::newRow("ok") << u"0.0.0.0"_s << u"/etc/farside/console.crt"_s << u"/etc/farside/console.key"_s << true;
        QTest::newRow("ipv6") << u"::1"_s << u"/etc/farside/console.crt"_s << u"/etc/farside/console.key"_s << true;
        QTest::newRow("hostname") << u"example.invalid"_s << u"/etc/farside/console.crt"_s << u"/etc/farside/console.key"_s << false;
        QTest::newRow("empty address") << QString() << u"/etc/farside/console.crt"_s << u"/etc/farside/console.key"_s << false;
        QTest::newRow("relative certificate") << u"0.0.0.0"_s << u"console.crt"_s << u"/etc/farside/console.key"_s << false;
        QTest::newRow("unclean key") << u"0.0.0.0"_s << u"/etc/farside/console.crt"_s << u"/etc/farside/../farside/console.key"_s << false;
        QTest::newRow("empty key") << u"0.0.0.0"_s << u"/etc/farside/console.crt"_s << QString() << false;
    }
    void addressAndTlsPathsMustBeNumericAbsoluteAndClean()
    {
        QFETCH(QString, address);
        QFETCH(QString, certificate);
        QFETCH(QString, key);
        QFETCH(bool, valid);
        QCOMPARE(BrokerStartupChecks::validAddressAndTlsPaths(address, certificate, key), valid);
    }

    void bothBrokersNameThemselvesInTheRefusal()
    {
        QVERIFY(QByteArray(BrokerStartupChecks::invalidOptionsMessage(true)).startsWith("Virtual host requires"));
        QVERIFY(QByteArray(BrokerStartupChecks::invalidOptionsMessage(false)).startsWith("Console host requires"));
    }

    void tlsFilesMustExistAndMatch()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString certificate = directory.filePath(u"c.pem"_s);
        const QString key = directory.filePath(u"k.pem"_s);
        for (const bool virtualHost : {true, false}) QVERIFY(!BrokerStartupChecks::tlsFilesUsable(virtualHost, certificate, key)); // missing
        const auto openssl = QStandardPaths::findExecutable(u"openssl"_s);
        if (openssl.isEmpty()) QSKIP("OpenSSL fixture generator unavailable");
        QProcess process;
        process.start(openssl, {u"req"_s, u"-x509"_s, u"-newkey"_s, u"rsa:2048"_s, u"-nodes"_s, u"-days"_s, u"1"_s, u"-subj"_s, u"/CN=krdp-test"_s,
                                u"-out"_s, certificate, u"-keyout"_s, key});
        QVERIFY(process.waitForFinished(10000) && process.exitCode() == 0);
        for (const bool virtualHost : {true, false}) QVERIFY(BrokerStartupChecks::tlsFilesUsable(virtualHost, certificate, key));
        QVERIFY(!BrokerStartupChecks::tlsFilesUsable(false, key, certificate)); // swapped: not a matching pair
    }
};

QTEST_GUILESS_MAIN(BrokerStartupChecksTest)

#include "BrokerStartupChecksTest.moc"
