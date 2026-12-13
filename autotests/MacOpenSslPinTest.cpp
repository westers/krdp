// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// The root processes pin OpenSSL (empty config, empty module and engine folders) with dropQtPluginEnvironment(), the very function their
// main() calls. TLS must still work with the pins and with hostile values in the environment before them: a real TLS handshake over a
// socketpair between an OpenSSL server and client in this process, TLS 1.2 or newer, and the default provider still loads.
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <thread>

#include <QTest>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/provider.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include "QtPluginPin.h"

namespace
{
struct Credentials {
    EVP_PKEY *key = nullptr;
    X509 *cert = nullptr;
};

Credentials selfSigned()
{
    Credentials c;
    c.key = EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", size_t(2048));
    c.cert = X509_new();
    if (!c.key || !c.cert) return c;
    ASN1_INTEGER_set(X509_get_serialNumber(c.cert), 1);
    X509_gmtime_adj(X509_getm_notBefore(c.cert), 0);
    X509_gmtime_adj(X509_getm_notAfter(c.cert), 3600);
    X509_set_pubkey(c.cert, c.key);
    X509_NAME *name = X509_get_subject_name(c.cert);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>("localhost"), -1, -1, 0);
    X509_set_issuer_name(c.cert, name);
    X509_sign(c.cert, c.key, EVP_sha256());
    return c;
}
}

class MacOpenSslPinTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void tlsHandshakeCompletesWithThePinsAndHostileVariables()
    {
        // What a hostile caller could set: the pins must replace all of it.
        qputenv("OPENSSL_CONF", "/opt/homebrew/etc/openssl@3/openssl.cnf");
        qputenv("OPENSSL_MODULES", "/opt/homebrew/lib");
        qputenv("OPENSSL_ENGINES", "/opt/homebrew/lib");
        qputenv("QT_PLUGIN_PATH", "/opt/homebrew/share/qt/plugins");
        KRdp::dropQtPluginEnvironment();
        QCOMPARE(qgetenv("OPENSSL_CONF"), QByteArray("/dev/null"));
        QCOMPARE(qgetenv("OPENSSL_MODULES"), QByteArray("/var/empty"));
        QCOMPARE(qgetenv("OPENSSL_ENGINES"), QByteArray("/var/empty"));
        QVERIFY(qgetenv("QT_PLUGIN_PATH").isEmpty());

        // OpenSSL reads its configuration at first use: nothing was touched before this point.
        QVERIFY(OPENSSL_init_ssl(OPENSSL_INIT_LOAD_CONFIG, nullptr) == 1);
        QVERIFY(OSSL_PROVIDER_available(nullptr, "default") == 1);

        const Credentials credentials = selfSigned();
        QVERIFY(credentials.key && credentials.cert);
        int fds[2];
        QCOMPARE(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);

        SSL_CTX *serverContext = SSL_CTX_new(TLS_server_method());
        SSL_CTX *clientContext = SSL_CTX_new(TLS_client_method());
        QVERIFY(serverContext && clientContext);
        QCOMPARE(SSL_CTX_use_certificate(serverContext, credentials.cert), 1);
        QCOMPARE(SSL_CTX_use_PrivateKey(serverContext, credentials.key), 1);
        SSL *server = SSL_new(serverContext);
        SSL *client = SSL_new(clientContext);
        SSL_set_fd(server, fds[0]);
        SSL_set_fd(client, fds[1]);

        std::atomic<int> serverResult{0};
        std::thread serverThread([&] { serverResult = SSL_accept(server); });
        const int clientResult = SSL_connect(client);
        serverThread.join();

        QCOMPARE(clientResult, 1);
        QCOMPARE(serverResult.load(), 1);
        QVERIFY2(SSL_version(client) >= TLS1_2_VERSION, SSL_get_version(client));
        QCOMPARE(SSL_version(server), SSL_version(client));
        const char ping[] = "ping";
        char buffer[8] = {};
        std::thread writer([&] { SSL_write(client, ping, 4); });
        QCOMPARE(SSL_read(server, buffer, sizeof buffer), 4);
        writer.join();
        QCOMPARE(QByteArray(buffer, 4), QByteArray("ping"));

        SSL_free(server);
        SSL_free(client);
        SSL_CTX_free(serverContext);
        SSL_CTX_free(clientContext);
        X509_free(credentials.cert);
        EVP_PKEY_free(credentials.key);
        ::close(fds[0]);
        ::close(fds[1]);
    }
};

QTEST_GUILESS_MAIN(MacOpenSslPinTest)
#include "MacOpenSslPinTest.moc"
