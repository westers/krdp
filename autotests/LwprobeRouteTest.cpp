// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
// Throwaway test route for the login-window plan A (task A5); removed at the end of plan B.
// Each guarded place refuses today's input without FARSIDE_LWPROBE_ALLOW_ROOT_WORKER and accepts it with the switch.
#include <QTest>

#include "ConsoleAdmission.h"
#include "ConsoleHandoff.h"
#include "ConsoleSeat.h"
#include "ConsoleWorkerWire.h"
#include "LwprobeRoute.h"

using namespace KRdp;

namespace
{
ConsoleSeat::Session rootSeatSession()
{
    ConsoleSeat::Session session;
    session.id = QStringLiteral("console-0");
    session.user = QStringLiteral("loginwindow");
    session.seat = QStringLiteral("seat0");
    session.type = QStringLiteral("wayland");
    session.sessionClass = QStringLiteral("user");
    session.state = QStringLiteral("active");
    session.active = true;
    session.uid = 0;
    return session;
}
}

class LwprobeRouteTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void theSwitchIsExactlyOne()
    {
        QVERIFY(LwprobeRoute::switchedOn("1"));
        QVERIFY(!LwprobeRoute::switchedOn(""));
        QVERIFY(!LwprobeRoute::switchedOn("0"));
        QVERIFY(!LwprobeRoute::switchedOn("true"));
        QVERIFY(!LwprobeRoute::switchedOn("11"));
        QVERIFY(!LwprobeRoute::switchedOn(" 1"));
    }

    void theTestProcessHasNoSwitch()
    {
        // The default of every guarded place reads the environment of this process: it must be off here (and always off off macOS).
        QVERIFY(!LwprobeRoute::enabled());
        QVERIFY(!LwprobeRoute::admittedUid().has_value());
    }

    void accountNames_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("valid");
        QTest::newRow("plain") << QStringLiteral("westers") << true;
        QTest::newRow("underscore start") << QStringLiteral("_www") << true;
        QTest::newRow("digits and dash") << QStringLiteral("a1-b_2") << true;
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("digit first") << QStringLiteral("1abc") << false;
        QTest::newRow("dash first") << QStringLiteral("-abc") << false;
        QTest::newRow("upper case") << QStringLiteral("Steve") << false;
        QTest::newRow("space") << QStringLiteral("a b") << false;
        QTest::newRow("quote") << QStringLiteral("a\"b") << false;
        QTest::newRow("markup") << QStringLiteral("a<b>") << false;
        QTest::newRow("slash") << QStringLiteral("a/b") << false;
        QTest::newRow("newline") << QStringLiteral("a\nb") << false;
        QTest::newRow("32 characters") << QString(32, QLatin1Char('a')) << false;
        QTest::newRow("31 characters") << QString(31, QLatin1Char('a')) << true;
    }
    void accountNames()
    {
        QFETCH(QString, name);
        QFETCH(bool, valid);
        QCOMPARE(LwprobeRoute::validAccountName(name), valid);
    }

    void theAdmittedUidNeedsTheSwitchAndAValidNonRootAccount()
    {
        const auto lookup = [](const QString &name) -> std::optional<quint32> {
            if (name == QLatin1String("westers")) return 501u;
            if (name == QLatin1String("daemon")) return 0u;
            return std::nullopt;
        };
        QCOMPARE(LwprobeRoute::admittedUid(true, QStringLiteral("westers"), lookup), std::optional<quint32>(501));
        QVERIFY(!LwprobeRoute::admittedUid(false, QStringLiteral("westers"), lookup)); // switch off
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("nobody-here"), lookup)); // unknown account
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("daemon"), lookup)); // never uid 0
        QVERIFY(!LwprobeRoute::admittedUid(true, QString(), lookup)); // no name
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("Westers"), lookup)); // not a valid name
        QVERIFY(!LwprobeRoute::admittedUid(true, QStringLiteral("westers"), {})); // no lookup
    }

    // Guarded place 1: Target::valid() accepts uid 0.
    void targetWithUidZero()
    {
        const ConsoleHandoff::Target root{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("console-0"), 0};
        QVERIFY(!root.valid()); // default: switch off in this process
        QVERIFY(!root.valid(false));
        QVERIFY(root.valid(true));
        const ConsoleHandoff::Target user{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("console-501"), 501};
        QVERIFY(user.valid());
        QVERIFY(user.valid(false));
        QVERIFY(user.valid(true));
        // The switch widens only the uid test.
        QVERIFY(!(ConsoleHandoff::Target{ConsoleSeat::Adapter::None, QStringLiteral("console-0"), 0}.valid(true)));
        QVERIFY(!(ConsoleHandoff::Target{ConsoleSeat::Adapter::PhysicalUser, QString(), 0}.valid(true)));
    }

    // The root seat's uid reaches the target only through activeSessionUid().
    void activeSessionUidOfTheRootSeat()
    {
        const QList<ConsoleSeat::Session> sessions{rootSeatSession()};
        QVERIFY(!ConsoleSeat::activeSessionUid(sessions, ConsoleSeat::Adapter::PhysicalUser).has_value());
        QVERIFY(!ConsoleSeat::activeSessionUid(sessions, ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("seat0"), false).has_value());
        QCOMPARE(ConsoleSeat::activeSessionUid(sessions, ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("seat0"), true), std::optional<quint32>(0));
        // Today's target of the same list without the switch is not valid (no uid).
        QVERIFY(!ConsoleHandoff::targetFor(sessions).valid());
    }

    // Guarded place 3: the admission accepts the named account on the root seat, and nobody else.
    void ownerOnlyAdmission()
    {
        const ConsoleHandoff::Target rootSeat{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("console-0"), 0};
        const ConsoleHandoff::Target userSeat{ConsoleSeat::Adapter::PhysicalUser, QStringLiteral("console-501"), 501};
        const std::optional<quint32> none;
        const std::optional<quint32> named = 501u;
        // Without the named account (switch off) the root seat admits nobody, as today.
        QVERIFY(!ConsoleAdmission::ownerOnly(rootSeat, 501u));
        QVERIFY(!ConsoleAdmission::ownerOnly(rootSeat, 501u, none));
        // With it, exactly that account.
        QVERIFY(ConsoleAdmission::ownerOnly(rootSeat, 501u, named));
        QVERIFY(!ConsoleAdmission::ownerOnly(rootSeat, 502u, named));
        QVERIFY(!ConsoleAdmission::ownerOnly(rootSeat, std::nullopt, named));
        // On a signed-in user's desktop the named account gets nothing extra, and the owner rule is unchanged.
        QVERIFY(ConsoleAdmission::ownerOnly(userSeat, 501u, none));
        QVERIFY(!ConsoleAdmission::ownerOnly(userSeat, 502u, none));
        QVERIFY(!ConsoleAdmission::ownerOnly(userSeat, 502u, std::optional<quint32>(502)));
        // Not a physical user seat: refused whatever the switch says.
        QVERIFY(!ConsoleAdmission::ownerOnly({ConsoleSeat::Adapter::Greeter, QStringLiteral("c1"), 0}, 501u, named));
        QVERIFY(!ConsoleAdmission::ownerOnly({ConsoleSeat::Adapter::None, QString(), 0}, 501u, named));
    }

    // Guarded place 4: the worker's hello with uid 0 (the broker decodes it).
    void helloWithUidZero()
    {
        const auto record = [](quint32 uid) {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream.setByteOrder(QDataStream::BigEndian);
            stream << QStringLiteral("console-x") << uid << QByteArray(16, 'x');
            return ConsoleWorkerWire::Record{ConsoleWorkerWire::Kind::Hello, payload};
        };
        QVERIFY(!ConsoleWorkerWire::hello(record(0)).has_value()); // switch off in this process
        QVERIFY(ConsoleWorkerWire::hello(record(501)).has_value()); // unchanged
        // The round trip of the production framing still works for a user uid.
        const QByteArray framed = ConsoleWorkerWire::frame(ConsoleWorkerWire::Hello{QStringLiteral("console-x"), 501, QByteArray(16, 'x')});
        QVERIFY(!framed.isEmpty());
    }
};

QTEST_GUILESS_MAIN(LwprobeRouteTest)
#include "LwprobeRouteTest.moc"
