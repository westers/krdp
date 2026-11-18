// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

// OPT-084 X-A3: BrokerControlRecords builds the KRDPCTL replies that ConsoleHostController and VirtualSessionTransport used to
// hand-build with a literal {"v", 1}. Each case below keeps the OLD literal, exactly as the call site had it, and requires the
// builder to serialise to the same compact JSON bytes (so the wire does not change).

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include "BrokerControlRecords.h"

using namespace KRdp;
using namespace Qt::StringLiterals;

namespace
{
QByteArray bytes(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}
}

class BrokerControlRecordsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void versionIsTheProtocolVersion()
    {
        QCOMPARE(LayoutControl::ProtocolVersion, 1);
        QCOMPARE(BrokerControlRecords::consoleScreensRequestAccepted().value(u"v"_s).toInt(), 1);
        QCOMPARE(BrokerControlRecords::consoleScreensRequestV2Accepted().value(u"v"_s).toInt(), 2);
    }

    // ConsoleHostController.cpp, refuseClient(): the reason shown to the own client before the disconnect.
    void notOwnerError()
    {
        const QString message = u"not the owner"_s;
        const QJsonObject old{{u"type"_s, u"error"_s}, {u"v"_s, 1}, {u"request"_s, u"console"_s}, {u"code"_s, u"not-owner"_s}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::requestError(u"console"_s, u"not-owner"_s, message)), bytes(old));
        QCOMPARE(BrokerControlRecords::requestError(u"console"_s, u"not-owner"_s, message), old);
    }

    // ConsoleHostController.cpp, `console-control` refuse lambda.
    void consoleControlError()
    {
        const QString code = u"invalid"_s;
        const QString message = u"console-control requires v1 and action acquire or release"_s;
        const QJsonObject old{{u"type"_s, u"error"_s}, {u"v"_s, 1}, {u"request"_s, u"console-control"_s}, {u"code"_s, code}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::requestError(u"console-control"_s, code, message)), bytes(old));
    }

    // ConsoleHostController.cpp, `console-control` success.
    void consoleControlAccepted()
    {
        const QString action = u"acquire"_s;
        const QJsonObject old{{u"type"_s, u"console-control"_s}, {u"v"_s, 1}, {u"ok"_s, true}, {u"action"_s, action}};
        QCOMPARE(bytes(BrokerControlRecords::consoleControlOk(action)), bytes(old));
    }

    // VirtualSessionTransport.cpp, the end of handleControlRecord(): a request the transport does not take.
    void unsupportedError()
    {
        const QJsonObject old{{u"type"_s, u"error"_s}, {u"v"_s, 1}, {u"code"_s, u"unsupported"_s},
                              {u"message"_s, u"virtual-session transport does not support this request"_s}};
        QCOMPARE(bytes(BrokerControlRecords::error(u"unsupported"_s, u"virtual-session transport does not support this request"_s)), bytes(old));
    }

    // ConsoleHostController.cpp `pointer-capture` (replyTo) and VirtualSessionTransport.cpp (return value): the same record.
    void pointerCaptureState_data()
    {
        QTest::addColumn<QJsonValue>("id");
        QTest::addColumn<quint64>("generation");
        QTest::newRow("string id") << QJsonValue(u"pc-1"_s) << quint64(7);
        QTest::newRow("number id") << QJsonValue(5) << quint64(0);
        QTest::newRow("missing id") << QJsonValue(QJsonValue::Undefined) << quint64(18446744073709551615ull);
    }
    void pointerCaptureState()
    {
        QFETCH(QJsonValue, id);
        QFETCH(quint64, generation);
        const QJsonObject old{{u"type"_s, u"pointer-capture-state"_s}, {u"v"_s, 1}, {u"supported"_s, false},
                              {u"id"_s, id}, {u"generation"_s, QString::number(generation)},
                              {u"error"_s, u"Pointer capture is unavailable or this connection no longer controls the desktop."_s}};
        QCOMPARE(bytes(BrokerControlRecords::pointerCaptureUnavailable(id, QString::number(generation))), bytes(old));
    }

    // ConsoleHostController.cpp, `console-screens-request` v1: the refuse lambda and the two `ok:true` answers.
    void consoleScreensRequestV1()
    {
        const QString message = u"invalid console-screens-request"_s;
        const QJsonObject refused{{u"type"_s, u"console-screens-request"_s}, {u"v"_s, 1}, {u"ok"_s, false}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensRequestRefused(message)), bytes(refused));
        const QJsonObject accepted{{u"type"_s, u"console-screens-request"_s}, {u"v"_s, 1}, {u"ok"_s, true}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensRequestAccepted()), bytes(accepted));
    }

    // ConsoleHostController.cpp, `console-screens-request` v2: refuse(code, message, extra), the prediction answer, and the taken answer.
    void consoleScreensRequestV2()
    {
        const QString code = u"tooManyScreens"_s;
        const QString message = u"too many"_s;
        QJsonObject refused{{u"type"_s, u"console-screens-request"_s}, {u"v"_s, 2}, {u"ok"_s, false}, {u"refusal"_s, code}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensRequestV2Refused(code, message)), bytes(refused));
        const QJsonObject predicted{{u"type"_s, u"console-screens-request"_s}, {u"v"_s, 2}, {u"ok"_s, true}, {u"refusal"_s, code}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensRequestV2Predicted(code, message)), bytes(predicted));
        QJsonObject taken{{u"type"_s, u"console-screens-request"_s}, {u"v"_s, 2}, {u"ok"_s, true}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensRequestV2Accepted()), bytes(taken));
        // The callers add keys afterwards; the result stays an ordinary QJsonObject.
        auto extended = BrokerControlRecords::consoleScreensRequestV2Accepted();
        extended.insert(u"message"_s, message);
        taken.insert(u"message"_s, message);
        QCOMPARE(bytes(extended), bytes(taken));
    }

    void consoleScreensRestore_data()
    {
        QTest::addColumn<bool>("ok");
        QTest::addColumn<QString>("message");
        QTest::newRow("ok") << true << QString();
        QTest::newRow("refused") << false << u"The host's screens are not turned off for this connection."_s;
    }
    void consoleScreensRestore()
    {
        QFETCH(bool, ok);
        QFETCH(QString, message);
        const QJsonObject old{{u"type"_s, u"console-screens-restore"_s}, {u"v"_s, 1}, {u"ok"_s, ok}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensRestore(ok, message)), bytes(old));
    }

    // ConsoleHostController.cpp `console-resize`: the three replies (refusal, broker result, topology-path result).
    void consoleResize_data()
    {
        QTest::addColumn<QString>("id");
        QTest::addColumn<bool>("ok");
        QTest::addColumn<QString>("message");
        QTest::newRow("refusal") << u"r1"_s << false << u"bad size"_s;
        QTest::newRow("done") << u"r2"_s << true << QString();
        QTest::newRow("empty id") << QString() << false << u"failed"_s;
    }
    void consoleResize()
    {
        QFETCH(QString, id);
        QFETCH(bool, ok);
        QFETCH(QString, message);
        const QJsonObject old{{u"type"_s, u"console-resize"_s}, {u"v"_s, 1}, {u"id"_s, id}, {u"ok"_s, ok}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::consoleResize(id, ok, message)), bytes(old));
    }

    void consoleScreensView()
    {
        const QString message = u"invalid console-screens-view"_s;
        const QJsonObject refused{{u"type"_s, u"console-screens-view"_s}, {u"v"_s, 1}, {u"ok"_s, false}, {u"message"_s, message}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensViewRefused(message)), bytes(refused));
        const QJsonArray surfaces{0, 2, 3};
        const QJsonObject taken{{u"type"_s, u"console-screens-view"_s}, {u"v"_s, 1}, {u"ok"_s, true}, {u"surfaces"_s, surfaces}};
        QCOMPARE(bytes(BrokerControlRecords::consoleScreensViewSurfaces(surfaces)), bytes(taken));
    }

    // ConsoleHostController.cpp (two places) and VirtualSessionTransport.cpp (three places).
    void topologyResult()
    {
        const QString id = u"t-9"_s;
        const QJsonObject topology{{u"revision"_s, 4}, {u"outputs"_s, QJsonArray{u"A"_s, u"B"_s}}};
        const QJsonObject old{{u"type"_s, u"topology-result"_s}, {u"v"_s, 1}, {u"id"_s, id}, {u"ok"_s, true}, {u"topology"_s, topology}};
        QCOMPARE(bytes(BrokerControlRecords::topologyResult(id, topology)), bytes(old));
    }

    // The `capabilities.clipboard` block both brokers carried (a copy each); the old code is reproduced here and compared for every
    // combination of the clipboard direction, the file direction and the file ceiling.
    void clipboardCapabilitiesMatchTheOldBlock_data()
    {
        using Direction = ConsoleClipboardPolicy::Direction;
        QTest::addColumn<int>("direction");
        QTest::addColumn<int>("files");
        QTest::addColumn<int>("ceiling");
        const QList<Direction> all{Direction::Both, Direction::HostToClient, Direction::ClientToHost, Direction::Off};
        const char *names[] = {"both", "h2c", "c2h", "off"};
        const char *ceilings[] = {"auto", "balanced", "rate"};
        for (int d = 0; d < 4; ++d) {
            for (int f = 0; f < 4; ++f) {
                for (int c = 0; c < 3; ++c) {
                    QTest::newRow(qPrintable(QStringLiteral("%1/%2/%3").arg(QLatin1String(names[d]), QLatin1String(names[f]), QLatin1String(ceilings[c]))))
                        << int(all[d]) << int(all[f]) << c;
                }
            }
        }
    }
    void clipboardCapabilitiesMatchTheOldBlock()
    {
        using Direction = ConsoleClipboardPolicy::Direction;
        QFETCH(int, direction);
        QFETCH(int, files);
        QFETCH(int, ceiling);
        const Direction clipboardDirection = Direction(direction);
        const Direction clipboardFiles = Direction(files);
        const ClipboardFilePacing::Ceiling fileCeiling = ceiling == 0 ? ClipboardFilePacing::Ceiling::none()
            : ceiling == 1                                            ? ClipboardFilePacing::Ceiling::balanced()
                                                                      : ClipboardFilePacing::Ceiling::rate(12'500'000);

        // The block as it stood in both controllers before OPT-084 X-A3.
        LayoutControl::ChannelCapabilities old;
        {
            const bool hostToClient = clipboardDirection == Direction::Both || clipboardDirection == Direction::HostToClient;
            const bool clientToHost = clipboardDirection == Direction::Both || clipboardDirection == Direction::ClientToHost;
            if (hostToClient || clientToHost) {
                old.clipboard = LayoutControl::ClipboardCapabilities{hostToClient, clientToHost, int(ConsoleWorkerWire::MaxClipboardBytes), true,
                                                                     int(ConsoleWorkerWire::MaxClipboardImageBytes), true,
                                                                     int(ConsoleWorkerWire::MaxClipboardHtmlBytes)};
                const bool filesHostToClient = hostToClient && (clipboardFiles == Direction::Both || clipboardFiles == Direction::HostToClient);
                const bool filesClientToHost = clientToHost && (clipboardFiles == Direction::Both || clipboardFiles == Direction::ClientToHost);
                if (filesHostToClient || filesClientToHost) {
                    LayoutControl::ClipboardCapabilities::Files filesGroup;
                    filesGroup.hostToClient = filesHostToClient;
                    filesGroup.clientToHost = filesClientToHost;
                    filesGroup.maxMode = fileCeiling.kind == ClipboardFilePacing::Ceiling::Kind::Rate ? u"cap"_s
                        : fileCeiling.kind == ClipboardFilePacing::Ceiling::Kind::Balanced            ? u"balanced"_s : u"auto"_s;
                    filesGroup.maxRateBytesPerSecond = qint64(fileCeiling.bytesPerSecond);
                    old.clipboard->files = filesGroup;
                }
            }
        }
        LayoutControl::ChannelCapabilities now;
        now.clipboard = BrokerControlRecords::clipboardCapabilities(clipboardDirection, clipboardFiles, fileCeiling);
        QCOMPARE(now.clipboard.has_value(), old.clipboard.has_value());
        QVERIFY(now == old);
        QCOMPARE(bytes(LayoutControl::capabilitiesRecord(now)), bytes(LayoutControl::capabilitiesRecord(old)));
    }
};

QTEST_APPLESS_MAIN(BrokerControlRecordsTest)
#include "BrokerControlRecordsTest.moc"
