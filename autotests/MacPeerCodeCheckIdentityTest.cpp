// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include "PeerCodeCheck.h"

using namespace KRdp;

/// Needs the Farside signing identity (scripts/mac/make-signing-identity.sh) and the keychain that holds it unlocked:
/// FARSIDE_TEST_CODESIGN_IDENTITY (name or hash), optionally FARSIDE_TEST_CODESIGN_KEYCHAIN (its path). Skipped otherwise.
/// It signs copies of system tools in a temporary folder; nothing is installed, nothing is started.
class MacPeerCodeCheckIdentityTest : public QObject
{
    Q_OBJECT
    QString m_identity;
    QString m_keychain;
    QTemporaryDir m_directory;

    QString copyOf(const QString &tool, const QString &name)
    {
        const QString target = m_directory.filePath(name);
        QFile::remove(target);
        return QFile::copy(tool, target) ? target : QString();
    }
    bool sign(const QString &file, const QString &identity, const QString &identifier)
    {
        QStringList arguments{QStringLiteral("--force"), QStringLiteral("--sign"), identity};
        if (identity != QStringLiteral("-") && !m_keychain.isEmpty()) arguments << QStringLiteral("--keychain") << m_keychain;
        arguments << QStringLiteral("--identifier") << identifier << file;
        QProcess codesign;
        codesign.start(QStringLiteral("/usr/bin/codesign"), arguments);
        if (!codesign.waitForFinished(30000) || codesign.exitCode() != 0) {
            qWarning().noquote() << "codesign failed:" << QString::fromLocal8Bit(codesign.readAllStandardError());
            return false;
        }
        return true;
    }

private Q_SLOTS:
    void initTestCase()
    {
        m_identity = qEnvironmentVariable("FARSIDE_TEST_CODESIGN_IDENTITY");
        m_keychain = qEnvironmentVariable("FARSIDE_TEST_CODESIGN_KEYCHAIN");
        if (m_identity.isEmpty()) QSKIP("FARSIDE_TEST_CODESIGN_IDENTITY is not set");
        QVERIFY(m_directory.isValid());
    }

    void anIdentityGivesACertificateBasedRequirement()
    {
        const QString program = copyOf(QStringLiteral("/bin/cat"), QStringLiteral("a"));
        QVERIFY(!program.isEmpty());
        QVERIFY(sign(program, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QString error;
        const QString requirement = PeerCodeCheck::designatedRequirement(program, &error);
        QVERIFY2(!requirement.isEmpty(), qPrintable(error));
        qInfo().noquote() << "designated requirement:" << requirement;
        QVERIFY2(requirement.contains(QStringLiteral("certificate leaf")), qPrintable(requirement));
        QVERIFY2(!requirement.contains(QStringLiteral("cdhash")), qPrintable(requirement));
    }

    void aRebuildOfTheSameProgramKeepsTheRequirement()
    {
        // Two different programs stand for two builds of the worker: different code, the same identity and identifier.
        const QString first = copyOf(QStringLiteral("/bin/cat"), QStringLiteral("build1"));
        const QString second = copyOf(QStringLiteral("/bin/sleep"), QStringLiteral("build2"));
        QVERIFY(sign(first, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QVERIFY(sign(second, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QString error;
        QVERIFY2(PeerCodeCheck::staticMatches(second, first, &error), qPrintable(error));
        QCOMPARE(PeerCodeCheck::designatedRequirement(second, &error), PeerCodeCheck::designatedRequirement(first, &error));
    }

    void anotherIdentifierOrAnAdHocSignatureDoesNotMatch()
    {
        const QString reference = copyOf(QStringLiteral("/bin/cat"), QStringLiteral("ref"));
        const QString otherName = copyOf(QStringLiteral("/bin/sleep"), QStringLiteral("other-name"));
        const QString adHoc = copyOf(QStringLiteral("/bin/echo"), QStringLiteral("ad-hoc"));
        QVERIFY(sign(reference, m_identity, QStringLiteral("io.github.westers.farside.signtest")));
        QVERIFY(sign(otherName, m_identity, QStringLiteral("io.github.westers.farside.somethingelse")));
        QVERIFY(sign(adHoc, QStringLiteral("-"), QStringLiteral("io.github.westers.farside.signtest")));
        QString error;
        QVERIFY(!PeerCodeCheck::staticMatches(otherName, reference, &error));
        QVERIFY(!error.isEmpty());
        error.clear();
        QVERIFY(!PeerCodeCheck::staticMatches(adHoc, reference, &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(MacPeerCodeCheckIdentityTest)
#include "MacPeerCodeCheckIdentityTest.moc"
