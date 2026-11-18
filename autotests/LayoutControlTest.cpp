// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#include <algorithm>

#include <QDataStream>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

#include "LayoutControl.h"
#include "RemoteMonitorGeometry.h"
#include "AudioPriority.h"

using namespace KRdp;
using namespace KRdp::LayoutControl;

namespace
{
HostMonitor realMonitor(const QString &id, QSize size, QPoint position, bool primary)
{
    return HostMonitor{
        .id = id,
        .name = id,
        .kind = Kind::Real,
        .size = size,
        .position = position,
        .scale = 1.0,
        .primary = primary,
        .lit = true,
        .standIn = false,
        .standInSize = {},
        .standInScale = {},
        .owner = QString(),
    };
}

/** DP-1 2560x1440 @(0,0) primary, HDMI-A-1 2560x1440 @(2560,0): hal9000's layout. */
Layout hal9000Layout()
{
    Layout layout;
    layout.monitors = {
        realMonitor(QStringLiteral("DP-1"), QSize(2560, 1440), QPoint(0, 0), true),
        realMonitor(QStringLiteral("HDMI-A-1"), QSize(2560, 1440), QPoint(2560, 0), false),
    };
    layout.owner = QString();
    layout.you = QStringLiteral("none");
    layout.caps = Caps{};
    return layout;
}
}

class LayoutControlTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    // STATS-S5: the optional `stats` group (KRDPCTL-V2-CONTRACT.md (g)); absent unless set.
    void capabilitiesStatsGroup()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("physical");
        const auto without = capabilitiesRecord(caps);
        QVERIFY(!without.contains(QStringLiteral("stats")));
        caps.stats = StatsCapabilities{};
        const auto record = capabilitiesRecord(caps);
        const auto stats = record.value(QStringLiteral("stats")).toObject();
        QCOMPARE(stats, (QJsonObject{{QStringLiteral("maxRateHz"), 4}, {QStringLiteral("events"), true}, {QStringLiteral("tcp"), true}}));
        QCOMPARE(record.value(QStringLiteral("protocol")).toInt(), ChannelProtocol);
        caps.stats = StatsCapabilities{2, false, false};
        const auto limited = capabilitiesRecord(caps).value(QStringLiteral("stats")).toObject();
        QCOMPARE(limited.value(QStringLiteral("maxRateHz")).toInt(), 2);
        QCOMPARE(limited.value(QStringLiteral("events")).toBool(true), false);
        QCOMPARE(limited.value(QStringLiteral("tcp")).toBool(true), false);
        // The whole record stays well inside the 64 KiB frame.
        QVERIFY(frame(record).size() < 1024);
    }

    // OPT-067: the optional `clipboard` group; absent unless set, old clients ignore it.
    void capabilitiesClipboardGroup()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        QVERIFY(!capabilitiesRecord(caps).contains(QStringLiteral("clipboard")));
        caps.clipboard = ClipboardCapabilities{true, false, 1024 * 1024};
        QCOMPARE(capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject(),
                 (QJsonObject{{QStringLiteral("hostToClient"), true}, {QStringLiteral("clientToHost"), false}, {QStringLiteral("maxBytes"), 1024 * 1024},
                              {QStringLiteral("clearedNotice"), true}})); // GAP-G1: the private `clipboard-cleared` notice is sent
        // Every other group is unchanged by it.
        ChannelCapabilities plain;
        plain.host = QStringLiteral("console");
        auto without = capabilitiesRecord(caps);
        without.remove(QStringLiteral("clipboard"));
        QCOMPARE(without, capabilitiesRecord(plain));
    }

    // OPT-072: pictures are advertised inside the group only when the host bridges them; an older client ignores the keys.
    void capabilitiesClipboardImages()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("virtual");
        caps.clipboard = ClipboardCapabilities{true, true, 1024 * 1024, true, 16 * 1024 * 1024};
        QCOMPARE(capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject(),
                 (QJsonObject{{QStringLiteral("hostToClient"), true}, {QStringLiteral("clientToHost"), true}, {QStringLiteral("maxBytes"), 1024 * 1024},
                              {QStringLiteral("images"), true}, {QStringLiteral("maxImageBytes"), 16 * 1024 * 1024}, {QStringLiteral("clearedNotice"), true}}));
        // images=false (the default) adds no key: the text-only group is byte-for-byte what OPT-067 sent.
        caps.clipboard = ClipboardCapabilities{true, true, 1024 * 1024, false, 16 * 1024 * 1024};
        QVERIFY(!capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject().contains(QStringLiteral("images")));
        QVERIFY(!capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject().contains(QStringLiteral("maxImageBytes")));
    }

    // OPT-077: formatted text is advertised inside the group only when the host bridges it; an older client ignores the keys.
    void capabilitiesClipboardHtml()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        caps.clipboard = ClipboardCapabilities{true, true, 1024 * 1024, true, 16 * 1024 * 1024, true, 8 * 1024 * 1024};
        QCOMPARE(capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject(),
                 (QJsonObject{{QStringLiteral("hostToClient"), true}, {QStringLiteral("clientToHost"), true}, {QStringLiteral("maxBytes"), 1024 * 1024},
                              {QStringLiteral("images"), true}, {QStringLiteral("maxImageBytes"), 16 * 1024 * 1024},
                              {QStringLiteral("html"), true}, {QStringLiteral("maxHtmlBytes"), 8 * 1024 * 1024}, {QStringLiteral("clearedNotice"), true}}));
        // html=false (the default) adds no key: the group is byte-for-byte what OPT-072 sent.
        caps.clipboard = ClipboardCapabilities{true, true, 1024 * 1024, true, 16 * 1024 * 1024};
        const auto group = capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject();
        QVERIFY(!group.contains(QStringLiteral("html")));
        QVERIFY(!group.contains(QStringLiteral("maxHtmlBytes")));
    }

    // OPT-078: the `files` subgroup, only when the host offers file copy; an older client ignores it.
    void capabilitiesClipboardFiles()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        caps.clipboard = ClipboardCapabilities{true, true, 1024 * 1024, true, 16 * 1024 * 1024, true, 8 * 1024 * 1024};
        QVERIFY(!capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject().contains(QStringLiteral("files")));
        ClipboardCapabilities::Files files;
        files.hostToClient = true;
        caps.clipboard->files = files;
        auto group = capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject();
        QCOMPARE(group.value(QStringLiteral("files")).toObject(),
                 (QJsonObject{{QStringLiteral("hostToClient"), true}, {QStringLiteral("clientToHost"), false}, {QStringLiteral("maxMode"), QStringLiteral("auto")},
                              {QStringLiteral("huge"), true}, {QStringLiteral("transfer"), true},
                              // OPT-078 small files: the in-flight window this host serves and requests under (additive)
                              {QStringLiteral("window"), QJsonObject{{QStringLiteral("maxBytes"), 4194304}, {QStringLiteral("maxCount"), 128}}},
                              // GAP-G3: the host never offers the client's staged files back (additive)
                              {QStringLiteral("hostNeverEchoes"), true}}));
        // the rest of the group is what OPT-077 sent
        group.remove(QStringLiteral("files"));
        caps.clipboard->files.reset();
        QCOMPARE(group, capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject());
        // a ceiling is told only as "cap" with its rate, "balanced" without one
        caps.clipboard->files = files;
        caps.clipboard->files->maxMode = QStringLiteral("cap");
        caps.clipboard->files->maxRateBytesPerSecond = 2'500'000;
        auto capped = capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject().value(QStringLiteral("files")).toObject();
        QCOMPARE(capped.value(QStringLiteral("maxMode")).toString(), QStringLiteral("cap"));
        QCOMPARE(capped.value(QStringLiteral("maxRateBytesPerSecond")).toInteger(), qint64(2'500'000));
        caps.clipboard->files->maxMode = QStringLiteral("balanced");
        capped = capabilitiesRecord(caps).value(QStringLiteral("clipboard")).toObject().value(QStringLiteral("files")).toObject();
        QVERIFY(!capped.contains(QStringLiteral("maxRateBytesPerSecond")));
        QVERIFY(frame(capabilitiesRecord(caps)).size() < 2048);
    }

    // OPT-071: the optional `deskActivity` group; absent unless set (the Virtual route never sets it), old clients ignore it.
    void capabilitiesDeskActivityGroup()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        QVERIFY(!capabilitiesRecord(caps).contains(QStringLiteral("deskActivity")));
        caps.deskActivity = DeskActivityCapabilities{};
        QCOMPARE(capabilitiesRecord(caps).value(QStringLiteral("deskActivity")).toObject(),
                 (QJsonObject{{QStringLiteral("pointer"), true}, {QStringLiteral("maxRateHz"), 4}, {QStringLiteral("idleMs"), 10000}}));
        ChannelCapabilities plain;
        plain.host = QStringLiteral("console");
        auto without = capabilitiesRecord(caps);
        without.remove(QStringLiteral("deskActivity"));
        QCOMPARE(without, capabilitiesRecord(plain));
    }

    // OPT-058 (T4): `devices.availability` carries the admission-time state and advertises the push.
    void capabilitiesDeviceAvailability()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        caps.devices = DeviceCapabilities{};
        const auto plain = capabilitiesRecord(caps).value(QStringLiteral("devices")).toObject();
        QVERIFY(!plain.contains(QStringLiteral("availability")));
        caps.devices->availabilityPush = true;
        caps.devices->cameraSessionAvailable = false;
        caps.devices->microphoneSessionAvailable = false;
        const auto devices = capabilitiesRecord(caps).value(QStringLiteral("devices")).toObject();
        QCOMPARE(devices.value(QStringLiteral("availability")).toObject(),
                 (QJsonObject{{QStringLiteral("push"), true}, {QStringLiteral("camera"), false}, {QStringLiteral("microphone"), false}}));
    }

    // OPT-060 S6: `capabilities.console.screens`, the `console-screens` record and old-client compatibility.
    void capabilitiesConsoleScreens()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        QVERIFY(!capabilitiesRecord(caps).contains(QStringLiteral("console"))); // absent unless advertised
        caps.consoleScreens = ConsoleScreensCapabilities{true, true, true};
        const auto record = capabilitiesRecord(caps);
        QCOMPARE(record.value(QStringLiteral("console")).toObject().value(QStringLiteral("screens")).toObject(),
                 (QJsonObject{{QStringLiteral("replace"), true}, {QStringLiteral("restore"), true}, {QStringLiteral("request"), true}}));
        QCOMPARE(record.value(QStringLiteral("protocol")).toInt(), ChannelProtocol); // no protocol bump: a gap group
        // An old client that knows none of it still finds every group it used.
        for (const char *key : {"layout", "virtualSessions", "topology"}) QVERIFY(record.contains(QLatin1String(key)));
        caps.consoleScreens = ConsoleScreensCapabilities{true, false};
        QVERIFY(!capabilitiesRecord(caps).value(QStringLiteral("console")).toObject().value(QStringLiteral("screens")).toObject().value(QStringLiteral("restore")).toBool());
        QVERIFY(frame(record).size() < 1024);
    }

    // OPT-060 D0: `console-screens-request`, the gap channel for a client with one monitor.
    void consoleScreensRequestWire()
    {
        const auto oneMonitor = QVector<VideoMonitor>{{QRect(0, 0, 1920, 1080), true}};
        const auto request = consoleScreensRequestRecord(oneMonitor);
        QCOMPARE(request.value(QStringLiteral("type")).toString(), QStringLiteral("console-screens-request"));
        QCOMPARE(parseConsoleScreensRequest(request), std::optional(oneMonitor));
        // A lone monitor is the primary whether or not it says so.
        auto unmarked = request;
        auto monitors = unmarked.value(QStringLiteral("monitors")).toArray();
        auto first = monitors.at(0).toObject();
        first.remove(QStringLiteral("primary"));
        monitors.replace(0, first);
        unmarked.insert(QStringLiteral("monitors"), monitors);
        QCOMPARE(parseConsoleScreensRequest(unmarked), std::optional(oneMonitor));
        const QVector<VideoMonitor> two{{QRect(0, 0, 1920, 1080), true}, {QRect(1920, 0, 1280, 1024), false}};
        QCOMPARE(parseConsoleScreensRequest(consoleScreensRequestRecord(two)), std::optional(two));
        // The requestId is taken off by the caller; the strict parser then sees exactly the documented keys.
        auto withId = request;
        withId.insert(QStringLiteral("requestId"), QStringLiteral("r1"));
        QVERIFY(!parseConsoleScreensRequest(withId));
    }

    void consoleScreensRequestRefusesMalformed_data()
    {
        QTest::addColumn<QJsonObject>("record");
        const auto good = consoleScreensRequestRecord({{QRect(0, 0, 1920, 1080), true}});
        const auto edit = [&good](const char *key, const QJsonValue &value) { auto r = good; r.insert(QLatin1String(key), value); return r; };
        const auto monitor = [](const QJsonObject &fields) { auto m = QJsonObject{{QStringLiteral("x"), 0}, {QStringLiteral("y"), 0}, {QStringLiteral("width"), 1920}, {QStringLiteral("height"), 1080}}; for (auto it = fields.begin(); it != fields.end(); ++it) m.insert(it.key(), it.value()); return m; };
        const auto withMonitors = [&good](const QJsonArray &monitors) { auto r = good; r.insert(QStringLiteral("monitors"), monitors); return r; };
        QTest::newRow("wrong type") << edit("type", QStringLiteral("console-screens"));
        QTest::newRow("wrong version") << edit("v", 2);
        QTest::newRow("replace false") << edit("replace", false);
        QTest::newRow("replace missing") << [&good] { auto r = good; r.remove(QStringLiteral("replace")); return r; }();
        QTest::newRow("unknown field") << edit("extra", 1);
        QTest::newRow("monitors not array") << edit("monitors", QStringLiteral("x"));
        QTest::newRow("no monitors") << withMonitors({});
        QTest::newRow("17 monitors") << [&] { QJsonArray a; for (int i = 0; i < 17; ++i) a.append(monitor({{QStringLiteral("x"), i * 700}, {QStringLiteral("width"), 640}, {QStringLiteral("height"), 640}, {QStringLiteral("primary"), i == 0}})); return withMonitors(a); }();
        QTest::newRow("monitor not object") << withMonitors({1});
        QTest::newRow("unknown monitor field") << withMonitors({monitor({{QStringLiteral("scale"), 1.5}})});
        QTest::newRow("fractional width") << withMonitors({monitor({{QStringLiteral("width"), 1920.5}})});
        QTest::newRow("string width") << withMonitors({monitor({{QStringLiteral("width"), QStringLiteral("1920")}})});
        QTest::newRow("too small") << withMonitors({monitor({{QStringLiteral("width"), 639}})});
        QTest::newRow("too large") << withMonitors({monitor({{QStringLiteral("height"), 4097}})});
        QTest::newRow("coordinate out of range") << withMonitors({monitor({{QStringLiteral("x"), 40000}})});
        QTest::newRow("primary not bool") << withMonitors({monitor({{QStringLiteral("primary"), 1}})});
        QTest::newRow("two without primary") << withMonitors({monitor({}), monitor({{QStringLiteral("x"), 1920}})});
        QTest::newRow("two primaries") << withMonitors({monitor({{QStringLiteral("primary"), true}}), monitor({{QStringLiteral("x"), 1920}, {QStringLiteral("primary"), true}})});
        QTest::newRow("overlap") << withMonitors({monitor({{QStringLiteral("primary"), true}}), monitor({{QStringLiteral("x"), 1000}})});
        QTest::newRow("union over the RDP limit") << withMonitors({monitor({{QStringLiteral("primary"), true}}), monitor({{QStringLiteral("x"), 9000}})});
    }
    void consoleScreensRequestRefusesMalformed()
    {
        QFETCH(QJsonObject, record);
        QVERIFY(!parseConsoleScreensRequest(record));
    }

    // OPT-060 M-3: capabilities.console.screens {mapped, maxScreens, view} and the v2 request.
    void capabilitiesConsoleScreensMapped()
    {
        ChannelCapabilities caps;
        caps.host = QStringLiteral("console");
        caps.consoleScreens = ConsoleScreensCapabilities{true, true, true, true, 4, true};
        const auto screens = capabilitiesRecord(caps).value(QStringLiteral("console")).toObject().value(QStringLiteral("screens")).toObject();
        QCOMPARE(screens, (QJsonObject{{QStringLiteral("replace"), true}, {QStringLiteral("restore"), true}, {QStringLiteral("request"), true},
                                       {QStringLiteral("mapped"), true}, {QStringLiteral("maxScreens"), 4}, {QStringLiteral("view"), true}}));
        // Not offered = the keys are absent, which a client reads as false / 0.
        caps.consoleScreens = ConsoleScreensCapabilities{true, true, true};
        const auto plain = capabilitiesRecord(caps).value(QStringLiteral("console")).toObject().value(QStringLiteral("screens")).toObject();
        for (const char *key : {"mapped", "maxScreens", "view"}) QVERIFY(!plain.contains(QLatin1String(key)));
        caps.consoleScreens = ConsoleScreensCapabilities{true, true, true, true, 4, true};
        QVERIFY(frame(capabilitiesRecord(caps)).size() < 1024);
    }

    void consoleScreensMappedRequestWire()
    {
        ConsoleScreensMappedRequest request;
        request.monitors = {{QStringLiteral("eDP-1"), QRect(0, 0, 1920, 1080), 125, true}};
        auto record = consoleScreensMappedRequestRecord(request);
        QCOMPARE(record.value(QStringLiteral("v")).toInt(), 2);
        QCOMPARE(record.value(QStringLiteral("layout")).toString(), QStringLiteral("mapped"));
        QVERIFY(!record.contains(QStringLiteral("mapping"))); // optional: missing = the default mapping
        QString refusal;
        QCOMPARE(parseConsoleScreensMappedRequest(record, &refusal), std::optional(request));
        // Two monitors, a partial mapping, fractional scale 1.25 survives exactly.
        request.monitors.append({QStringLiteral("HDMI-1"), QRect(1920, 0, 2560, 1440), 100, false});
        request.mapping = {{QStringLiteral("DP-1"), QStringLiteral("HDMI-1")}};
        record = consoleScreensMappedRequestRecord(request);
        QCOMPARE(parseConsoleScreensMappedRequest(record), std::optional(request));
        // The wire spelling is host/monitor; hostOutput/clientMonitor is accepted as an alias; mixing them is not.
        QCOMPARE(record.value(QStringLiteral("mapping")).toArray().at(0).toObject(), (QJsonObject{{QStringLiteral("host"), QStringLiteral("DP-1")}, {QStringLiteral("monitor"), QStringLiteral("HDMI-1")}}));
        auto spec = record;
        spec.insert(QStringLiteral("mapping"), QJsonArray{QJsonObject{{QStringLiteral("hostOutput"), QStringLiteral("DP-1")}, {QStringLiteral("clientMonitor"), QStringLiteral("HDMI-1")}}});
        QCOMPARE(parseConsoleScreensMappedRequest(spec), std::optional(request));
        spec.insert(QStringLiteral("mapping"), QJsonArray{QJsonObject{{QStringLiteral("host"), QStringLiteral("DP-1")}, {QStringLiteral("hostOutput"), QStringLiteral("DP-1")},
                                                                        {QStringLiteral("monitor"), QStringLiteral("HDMI-1")}}});
        QVERIFY(!parseConsoleScreensMappedRequest(spec));
        // A lone monitor is the primary whether or not it says so; an unknown HOST name is accepted (the broker reports it).
        ConsoleScreensMappedRequest lone;
        lone.monitors = {{QStringLiteral("only"), QRect(0, 0, 1366, 768), 100, false}};
        lone.mapping = {{QStringLiteral("not-a-connector"), QStringLiteral("only")}};
        const auto parsed = parseConsoleScreensMappedRequest(consoleScreensMappedRequestRecord(lone));
        QVERIFY(parsed); QVERIFY(parsed->monitors.first().primary); QCOMPARE(parsed->mapping, lone.mapping);
        // The v1 parser refuses a v2 record and the v2 parser a v1 record (strict keys and version).
        QVERIFY(!parseConsoleScreensRequest(record));
        QVERIFY(!parseConsoleScreensMappedRequest(consoleScreensRequestRecord({{QRect(0, 0, 1920, 1080), true}})));
        // A monitor larger than 4096 is allowed here (the planner scales its stand-in down).
        ConsoleScreensMappedRequest big;
        big.monitors = {{QStringLiteral("8k"), QRect(0, 0, 7680, 4320), 200, true}};
        QVERIFY(parseConsoleScreensMappedRequest(consoleScreensMappedRequestRecord(big)));
    }

    void consoleScreensMappedRequestRefusesMalformed_data()
    {
        QTest::addColumn<QJsonObject>("record");
        QTest::addColumn<QString>("code");
        ConsoleScreensMappedRequest base;
        base.monitors = {{QStringLiteral("a"), QRect(0, 0, 1920, 1080), 100, true}, {QStringLiteral("b"), QRect(1920, 0, 1920, 1080), 100, false}};
        base.mapping = {{QStringLiteral("DP-1"), QStringLiteral("b")}};
        const auto good = consoleScreensMappedRequestRecord(base);
        const auto edit = [&good](const char *key, const QJsonValue &value) { auto r = good; r.insert(QLatin1String(key), value); return r; };
        const auto monitor = [](const QJsonObject &fields) {
            QJsonObject m{{QStringLiteral("id"), QStringLiteral("m")}, {QStringLiteral("x"), 0}, {QStringLiteral("y"), 0}, {QStringLiteral("width"), 1920}, {QStringLiteral("height"), 1080}, {QStringLiteral("primary"), true}};
            for (auto it = fields.begin(); it != fields.end(); ++it) m.insert(it.key(), it.value());
            return m;
        };
        const auto withMonitors = [&edit](const QJsonArray &monitors) { return edit("monitors", monitors); };
        const auto withMapping = [&edit](const QJsonArray &mapping) { return edit("mapping", mapping); };
        const auto entry = [](const QString &host, const QString &mon) { return QJsonObject{{QStringLiteral("hostOutput"), host}, {QStringLiteral("clientMonitor"), mon}}; };
        const QString invalid = QStringLiteral("invalid");
        QTest::newRow("wrong type") << edit("type", QStringLiteral("console-screens")) << invalid;
        QTest::newRow("v1") << edit("v", 1) << invalid;
        QTest::newRow("v3") << edit("v", 3) << invalid;
        QTest::newRow("replace false") << edit("replace", false) << invalid;
        QTest::newRow("layout missing") << [&good] { auto r = good; r.remove(QStringLiteral("layout")); return r; }() << invalid;
        QTest::newRow("layout other") << edit("layout", QStringLiteral("client")) << invalid;
        QTest::newRow("unknown field") << edit("extra", 1) << invalid;
        QTest::newRow("requestId left in") << edit("requestId", QStringLiteral("x")) << invalid;
        QTest::newRow("monitors not array") << edit("monitors", QStringLiteral("x")) << invalid;
        QTest::newRow("no monitors") << withMonitors({}) << invalid;
        QTest::newRow("17 monitors") << [&] { QJsonArray a; for (int i = 0; i < 17; ++i) a.append(monitor({{QStringLiteral("id"), QString::number(i)}, {QStringLiteral("x"), i * 700}, {QStringLiteral("width"), 640}, {QStringLiteral("height"), 640}, {QStringLiteral("primary"), i == 0}})); return withMonitors(a); }() << invalid;
        QTest::newRow("monitor not object") << withMonitors({1}) << invalid;
        QTest::newRow("unknown monitor field") << withMonitors({monitor({{QStringLiteral("rotation"), 90}})}) << invalid;
        QTest::newRow("id missing") << withMonitors({[&] { auto m = monitor({}); m.remove(QStringLiteral("id")); return m; }()}) << invalid;
        QTest::newRow("id empty") << withMonitors({monitor({{QStringLiteral("id"), QString()}})}) << invalid;
        QTest::newRow("id 65 characters") << withMonitors({monitor({{QStringLiteral("id"), QString(65, QLatin1Char('x'))}})}) << invalid;
        QTest::newRow("id with a control character") << withMonitors({monitor({{QStringLiteral("id"), QStringLiteral("a\nb")}})}) << invalid;
        QTest::newRow("id not a string") << withMonitors({monitor({{QStringLiteral("id"), 7}})}) << invalid;
        QTest::newRow("duplicate id") << withMonitors({monitor({}), monitor({{QStringLiteral("x"), 1920}, {QStringLiteral("primary"), false}})}) << invalid;
        QTest::newRow("fractional width") << withMonitors({monitor({{QStringLiteral("width"), 1920.5}})}) << invalid;
        QTest::newRow("too small") << withMonitors({monitor({{QStringLiteral("height"), 639}})}) << invalid;
        QTest::newRow("too large") << withMonitors({monitor({{QStringLiteral("width"), 16385}})}) << invalid;
        QTest::newRow("coordinate out of range") << withMonitors({monitor({{QStringLiteral("x"), 40000}})}) << invalid;
        QTest::newRow("scale below 1") << withMonitors({monitor({{QStringLiteral("scale"), 0.75}})}) << invalid;
        QTest::newRow("scale above 4") << withMonitors({monitor({{QStringLiteral("scale"), 4.05}})}) << invalid;
        QTest::newRow("scale not in 0.05 steps") << withMonitors({monitor({{QStringLiteral("scale"), 1.33}})}) << invalid;
        QTest::newRow("scale not a number") << withMonitors({monitor({{QStringLiteral("scale"), QStringLiteral("1.25")}})}) << invalid;
        QTest::newRow("primary not bool") << withMonitors({monitor({{QStringLiteral("primary"), 1}})}) << invalid;
        QTest::newRow("two without primary") << withMonitors({monitor({{QStringLiteral("primary"), false}}), monitor({{QStringLiteral("id"), QStringLiteral("n")}, {QStringLiteral("x"), 1920}, {QStringLiteral("primary"), false}})}) << invalid;
        QTest::newRow("two primaries") << withMonitors({monitor({}), monitor({{QStringLiteral("id"), QStringLiteral("n")}, {QStringLiteral("x"), 1920}})}) << invalid;
        QTest::newRow("overlap") << withMonitors({monitor({}), monitor({{QStringLiteral("id"), QStringLiteral("n")}, {QStringLiteral("x"), 1000}, {QStringLiteral("primary"), false}})}) << invalid;
        QTest::newRow("mapping not array") << edit("mapping", QStringLiteral("x")) << invalid;
        QTest::newRow("17 mapping entries") << [&] { QJsonArray a; for (int i = 0; i < 17; ++i) a.append(entry(QStringLiteral("H%1").arg(i), QStringLiteral("a"))); return withMapping(a); }() << invalid;
        QTest::newRow("mapping entry not object") << withMapping({1}) << invalid;
        QTest::newRow("mapping unknown key") << withMapping({QJsonObject{{QStringLiteral("hostOutput"), QStringLiteral("DP-1")}, {QStringLiteral("clientMonitor"), QStringLiteral("a")}, {QStringLiteral("x"), 1}}}) << invalid;
        QTest::newRow("mapping host empty") << withMapping({entry(QString(), QStringLiteral("a"))}) << invalid;
        QTest::newRow("mapping host 129 characters") << withMapping({entry(QString(129, QLatin1Char('H')), QStringLiteral("a"))}) << invalid;
        QTest::newRow("mapping host not a string") << withMapping({QJsonObject{{QStringLiteral("hostOutput"), 3}, {QStringLiteral("clientMonitor"), QStringLiteral("a")}}}) << invalid;
        QTest::newRow("mapping duplicate host") << withMapping({entry(QStringLiteral("DP-1"), QStringLiteral("a")), entry(QStringLiteral("DP-1"), QStringLiteral("b"))}) << invalid;
        QTest::newRow("mapping client monitor not listed") << withMapping({entry(QStringLiteral("DP-1"), QStringLiteral("nope"))}) << QStringLiteral("unknownMonitor");
    }
    void consoleScreensMappedRequestRefusesMalformed()
    {
        QFETCH(QJsonObject, record);
        QFETCH(QString, code);
        QString refusal;
        QVERIFY(!parseConsoleScreensMappedRequest(record, &refusal));
        QCOMPARE(refusal, code);
    }

    void consoleScreensRecordCarriesTheMappedScreens()
    {
        ConsoleScreensDetail detail;
        detail.layout = QStringLiteral("mapped");
        detail.screens = {{QStringLiteral("DP-1"), QStringLiteral("Virtual-krdp-h0-1920x1080"), QStringLiteral("eDP-1"), 0, 1920, 1080, 1.25, true, true, false},
                          {QStringLiteral("HDMI-A-1"), QStringLiteral("Virtual-krdp-h1-1920x1080"), QStringLiteral("eDP-1"), 1, 1920, 1080, 1.25, false, true, false}};
        detail.unmappedMonitors = {QStringLiteral("DP-2")};
        detail.unknownHosts = {QStringLiteral("DP-9")};
        const auto record = consoleScreensRecord(true, true, QStringLiteral("connect"), detail);
        QCOMPARE(record.value(QStringLiteral("layout")).toString(), QStringLiteral("mapped"));
        const auto screens = record.value(QStringLiteral("screens")).toArray();
        QCOMPARE(screens.size(), 2);
        const auto first = screens.at(0).toObject();
        QCOMPARE(first.value(QStringLiteral("host")).toString(), QStringLiteral("DP-1"));
        QCOMPARE(first.value(QStringLiteral("output")).toString(), QStringLiteral("Virtual-krdp-h0-1920x1080"));
        QCOMPARE(first.value(QStringLiteral("monitor")).toString(), QStringLiteral("eDP-1"));
        QVERIFY(!first.contains(QStringLiteral("hostOutput"))); QVERIFY(!first.contains(QStringLiteral("clientMonitor")));
        QCOMPARE(first.value(QStringLiteral("surface")).toInt(), 0);
        QCOMPARE(first.value(QStringLiteral("width")).toInt(), 1920);
        QCOMPARE(first.value(QStringLiteral("scale")).toDouble(), 1.25);
        QVERIFY(first.value(QStringLiteral("primary")).toBool()); QVERIFY(first.value(QStringLiteral("default")).toBool());
        QCOMPARE(record.value(QStringLiteral("unmappedMonitors")).toArray(), QJsonArray{QStringLiteral("DP-2")});
        QCOMPARE(record.value(QStringLiteral("unknownHosts")).toArray(), QJsonArray{QStringLiteral("DP-9")});
        // Without detail the record is the v1 record, byte for byte.
        QCOMPARE(consoleScreensRecord(true, true, QStringLiteral("connect"), {}), consoleScreensRecord(true, true, QStringLiteral("connect")));
        QVERIFY(!consoleScreensRecord(true, true).contains(QStringLiteral("layout")));
        // M-8: a host screen was plugged or unplugged; the message is bounded.
        ConsoleScreensDetail change;
        change.message = QString(500, QLatin1Char('x'));
        const auto changed = consoleScreensRecord(false, false, QStringLiteral("hostScreensChanged"), change);
        QCOMPARE(changed.value(QStringLiteral("reason")).toString(), QStringLiteral("hostScreensChanged"));
        QCOMPARE(changed.value(QStringLiteral("message")).toString().size(), 300);
        QVERIFY(frame(record).size() < 4096);
    }

    // OPT-060 M-4: `console-screens-view`.
    void consoleScreensViewWire()
    {
        const auto record = consoleScreensViewRecord({QStringLiteral("Virtual-krdp-h0-1920x1080"), QStringLiteral("DP-1")});
        const auto parsed = parseConsoleScreensView(record);
        QVERIFY(parsed);
        QCOMPARE(parsed->names, (QStringList{QStringLiteral("Virtual-krdp-h0-1920x1080"), QStringLiteral("DP-1")}));
        QVERIFY(parsed->indices.isEmpty());
        // Integers are surface indices; an empty list is valid (this client shows nothing now).
        QJsonObject mixed = record;
        mixed.insert(QStringLiteral("visible"), QJsonArray{0, QStringLiteral("DP-2"), 3});
        const auto both = parseConsoleScreensView(mixed);
        QVERIFY(both); QCOMPARE(both->indices, (QVector<int>{0, 3})); QCOMPARE(both->names, QStringList{QStringLiteral("DP-2")});
        QVERIFY(parseConsoleScreensView(consoleScreensViewRecord({})));
        for (const auto &bad : {QJsonValue(1.5), QJsonValue(-1), QJsonValue(16), QJsonValue(true), QJsonValue(QString()), QJsonValue(QJsonObject{})}) {
            auto r = record; r.insert(QStringLiteral("visible"), QJsonArray{bad});
            QVERIFY2(!parseConsoleScreensView(r), qPrintable(QString::fromUtf8(QJsonDocument(QJsonArray{bad}).toJson(QJsonDocument::Compact))));
        }
        auto tooMany = record; QJsonArray a; for (int i = 0; i < 17; ++i) a.append(QString::number(i)); tooMany.insert(QStringLiteral("visible"), a);
        QVERIFY(!parseConsoleScreensView(tooMany));
        auto wrong = record; wrong.insert(QStringLiteral("v"), 2); QVERIFY(!parseConsoleScreensView(wrong));
        wrong = record; wrong.insert(QStringLiteral("extra"), 1); QVERIFY(!parseConsoleScreensView(wrong));
        wrong = record; wrong.remove(QStringLiteral("visible")); QVERIFY(!parseConsoleScreensView(wrong));
        wrong = record; wrong.insert(QStringLiteral("type"), QStringLiteral("console-screens")); QVERIFY(!parseConsoleScreensView(wrong));
    }

    void consoleScreensRecordShape()
    {
        const auto active = consoleScreensRecord(true, true);
        QCOMPARE(active, (QJsonObject{{QStringLiteral("type"), QStringLiteral("console-screens")}, {QStringLiteral("v"), ProtocolVersion},
                                      {QStringLiteral("active"), true}, {QStringLiteral("canRestore"), true}}));
        QCOMPARE(withRequestId(consoleScreensRecord(false, false), QStringLiteral("q")).value(QStringLiteral("requestId")).toString(), QStringLiteral("q"));
        // The optional reason is carried only when it is one of the known values.
        QVERIFY(!consoleScreensRecord(false, false).contains(QStringLiteral("reason")));
        QVERIFY(!consoleScreensRecord(false, false, QStringLiteral("nonsense")).contains(QStringLiteral("reason")));
        for (const char *reason : {"connect", "deskInput", "restoreRequest", "workerExit", "disconnect", "failed", "lockRestore", "tooManyScreens", "hostScreensChanged"}) {
            QCOMPARE(consoleScreensRecord(false, false, QString::fromLatin1(reason)).value(QStringLiteral("reason")).toString(), QString::fromLatin1(reason));
        }
        // The record survives the frame/deframe round trip an old client's parser performs; it is simply
        // an unknown `type` to it.
        Deframer deframer;
        deframer.feed(frame(active));
        const auto parsed = deframer.next();
        QVERIFY(parsed);
        QCOMPARE(parsed->value(QStringLiteral("type")).toString(), QStringLiteral("console-screens"));
        QVERIFY(!deframer.next());
        QVERIFY(!deframer.overflowed());
    }

    void audioPriorityRequestValidation()
    {
        QJsonObject record{{QStringLiteral("type"), QStringLiteral("audio-priority")},
                           {QStringLiteral("v"), 1}, {QStringLiteral("id"), QStringLiteral("p1")},
                           {QStringLiteral("enabled"), true}};
        const auto parsed = AudioPriority::parse(record);
        QVERIFY(parsed);
        QVERIFY(parsed->enabled);
        QCOMPARE(parsed->id, QStringLiteral("p1"));
        const auto reply = AudioPriority::reply(record, true);
        QCOMPARE(reply.value(QStringLiteral("id")), record.value(QStringLiteral("id")));
        QVERIFY(reply.value(QStringLiteral("ok")).toBool());
        QVERIFY(reply.value(QStringLiteral("effective")).toBool());
        for (const auto &key : {QStringLiteral("type"), QStringLiteral("v"), QStringLiteral("id"), QStringLiteral("enabled")}) {
            auto invalid = record;
            invalid.remove(key);
            QVERIFY(!AudioPriority::parse(invalid));
        }
        for (const QJsonValue &bad : {QJsonValue(1), QJsonValue(QStringLiteral("true")), QJsonValue()}) {
            auto invalid = record;
            invalid.insert(QStringLiteral("enabled"), bad);
            QVERIFY(!AudioPriority::parse(invalid));
        }
        record.insert(QStringLiteral("id"), QString(65, QLatin1Char('x')));
        QVERIFY(!AudioPriority::parse(record));
        QCOMPARE(AudioPriority::reply(record, false, QStringLiteral("invalid")).value(QStringLiteral("id")).toString().size(), 64);
    }

    // --- Codec ---

    void layoutRoundTripsAllFields()
    {
        auto layout = hal9000Layout();
        layout.owner = QStringLiteral("conn-1");
        layout.you = QStringLiteral("owner");
        layout.monitors[0].standIn = true;
        layout.monitors[0].lit = false;
        layout.monitors[0].standInSize = QSize(1920, 1080);
        layout.monitors[0].standInScale = 1.0;
        layout.monitors.append(HostMonitor{
            .id = QStringLiteral("virtual-1"),
            .name = QStringLiteral("virtual-1"),
            .kind = Kind::Virtual,
            .size = QSize(1920, 1080),
            .position = QPoint(5120, 0),
            .scale = 1.25,
            .primary = false,
            .lit = true,
            .standIn = false,
            .standInSize = {},
            .standInScale = {},
            .owner = QStringLiteral("conn-2"),
        });

        const QJsonObject object = toJson(layout);
        const auto roundTripped = layoutFromJson(object);
        QVERIFY(roundTripped.has_value());
        QCOMPARE(*roundTripped, layout);

        // The wire shapes are binding: size {w,h}, position {x,y}, kind as a
        // string, owner null when there is none.
        const auto monitors = object.value(QStringLiteral("monitors")).toArray();
        const auto dp1 = monitors.at(0).toObject();
        QCOMPARE(dp1.value(QStringLiteral("kind")).toString(), QStringLiteral("real"));
        QCOMPARE(dp1.value(QStringLiteral("size")).toObject(), (QJsonObject{{QStringLiteral("w"), 2560}, {QStringLiteral("h"), 1440}}));
        QCOMPARE(dp1.value(QStringLiteral("position")).toObject(), (QJsonObject{{QStringLiteral("x"), 0}, {QStringLiteral("y"), 0}}));
        QVERIFY(dp1.value(QStringLiteral("owner")).isNull());
        // Stood in: the presented size/scale ride along on the wire.
        QVERIFY(dp1.value(QStringLiteral("standIn")).toBool());
        QCOMPARE(dp1.value(QStringLiteral("standInSize")).toObject(), (QJsonObject{{QStringLiteral("w"), 1920}, {QStringLiteral("h"), 1080}}));
        QCOMPARE(dp1.value(QStringLiteral("standInScale")).toDouble(), 1.0);

        const auto virtual1 = monitors.at(2).toObject();
        QCOMPARE(virtual1.value(QStringLiteral("kind")).toString(), QStringLiteral("virtual"));
        QCOMPARE(virtual1.value(QStringLiteral("owner")).toString(), QStringLiteral("conn-2"));
        // Not stood in (it isn't even real): no standInSize/standInScale on the wire.
        QVERIFY(!virtual1.contains(QStringLiteral("standInSize")));
        QVERIFY(!virtual1.contains(QStringLiteral("standInScale")));

        QCOMPARE(object.value(QStringLiteral("owner")).toString(), QStringLiteral("conn-1"));
        QCOMPARE(object.value(QStringLiteral("you")).toString(), QStringLiteral("owner"));
        const auto caps = object.value(QStringLiteral("caps")).toObject();
        QCOMPARE(caps.value(QStringLiteral("maxOutputPx")).toInt(), ClientDisplay::MaxDimension);
        QCOMPARE(caps.value(QStringLiteral("maxUnionPx")).toInt(), ClientDisplay::MaxDesktopDimension);
    }

    void layoutWithNoOwnerRoundTripsToNull()
    {
        const auto layout = hal9000Layout();
        const auto object = toJson(layout);
        QVERIFY(object.value(QStringLiteral("owner")).isNull());
        const auto roundTripped = layoutFromJson(object);
        QVERIFY(roundTripped.has_value());
        QCOMPARE(roundTripped->owner, QString());
    }

    void standInFieldsOmittedWhenNotStoodIn() // fix round 1, ruling 1
    {
        auto layout = hal9000Layout();
        layout.monitors[0].standIn = false;
        layout.monitors[0].standInSize = QSize(1920, 1080); // stale; must not reach the wire
        layout.monitors[0].standInScale = 1.5;

        const auto object = toJson(layout);
        const auto dp1 = object.value(QStringLiteral("monitors")).toArray().at(0).toObject();
        QVERIFY(!dp1.value(QStringLiteral("standIn")).toBool());
        QVERIFY(!dp1.contains(QStringLiteral("standInSize")));
        QVERIFY(!dp1.contains(QStringLiteral("standInScale")));
    }

    // --- Chroma (OPT-045b, design §10 A10.4) ---

    void chromaFullMessageParsesAllFields()
    {
        const QJsonObject object{
            {QStringLiteral("motionGapMs"), 100},
            {QStringLiteral("restMs"), 150},
            {QStringLiteral("maxGapMs"), 1500},
        };
        const auto request = chromaFromJson(object);
        QVERIFY(request.has_value());
        QCOMPARE(request->motionGapMs, std::optional<int>(100));
        QCOMPARE(request->restMs, std::optional<int>(150));
        QCOMPARE(request->maxGapMs, std::optional<int>(1500));
    }

    void chromaPartialMessageLeavesOtherFieldsUnset()
    {
        const QJsonObject object{{QStringLiteral("maxGapMs"), 2000}};
        const auto request = chromaFromJson(object);
        QVERIFY(request.has_value());
        QVERIFY(!request->motionGapMs.has_value());
        QVERIFY(!request->restMs.has_value());
        QCOMPARE(request->maxGapMs, std::optional<int>(2000));
    }

    void chromaEmptyMessageSetsNothing()
    {
        const auto request = chromaFromJson(QJsonObject{});
        QVERIFY(request.has_value());
        QVERIFY(!request->motionGapMs.has_value());
        QVERIFY(!request->restMs.has_value());
        QVERIFY(!request->maxGapMs.has_value());
    }

    void chromaUnknownExtraFieldIsIgnored()
    {
        const QJsonObject object{
            {QStringLiteral("restMs"), 150},
            {QStringLiteral("preferAvc420"), true}, // a different debug action's field; not ours
        };
        const auto request = chromaFromJson(object);
        QVERIFY(request.has_value());
        QCOMPARE(request->restMs, std::optional<int>(150));
        QVERIFY(!request->motionGapMs.has_value());
        QVERIFY(!request->maxGapMs.has_value());
    }

    void chromaNonIntegerFieldIsMalformed()
    {
        // A field that IS present but is not a JSON number makes the whole message malformed,
        // exactly like a malformed "size" fails an apply's monitor entry: the caller answers
        // `error invalid` and applies nothing, rather than silently treating it as absent.
        const QJsonObject object{
            {QStringLiteral("motionGapMs"), 100},
            {QStringLiteral("restMs"), QStringLiteral("soon")},
        };
        QVERIFY(!chromaFromJson(object).has_value());
    }

    void chromaBooleanFieldIsMalformed()
    {
        // JSON true/false is not a number either, even though QJsonValue::toInt() would silently
        // read it as 0/garbage if this were not checked with isDouble() first.
        const QJsonObject object{{QStringLiteral("maxGapMs"), false}};
        QVERIFY(!chromaFromJson(object).has_value());
    }

    // The merge-over-current-policy and ChromaPolicy::isValid() range/ordering check that
    // SessionController::onControlChroma() runs after this parse are not reachable from here
    // (they need a live SessionWrapper/connection); VideoCodecSupportTest::chromaPolicyValidity
    // covers the pure isValid() rule the merge relies on, and research.md OPT-045b records the
    // hardware acceptance of the merge itself (A10.6: `chroma=5000,100,100` -> `error invalid`,
    // nothing applied).

    void errorAndLayoutRecordsCarryType()
    {
        QCOMPARE(errorRecord(Error{QStringLiteral("invalid"), QStringLiteral("boom")}).value(QStringLiteral("type")).toString(), QStringLiteral("error"));
        QCOMPARE(layoutRecord(hal9000Layout()).value(QStringLiteral("type")).toString(), QStringLiteral("layout"));
    }

    void errorRecordReleasedCodeRoundTrips()
    {
        // The desk-takeover-during-an-apply abandonment (server/HostLayoutExecutor.cpp) uses this
        // code; the client relies on it (not "invalid") to skip its fallback apply.
        const auto object = errorRecord(Error{QStringLiteral("released"), QStringLiteral("the layout was released while the apply was in progress")});
        QCOMPARE(object.value(QStringLiteral("type")).toString(), QStringLiteral("error"));
        QCOMPARE(object.value(QStringLiteral("code")).toString(), QStringLiteral("released"));
        QCOMPARE(object.value(QStringLiteral("message")).toString(), QStringLiteral("the layout was released while the apply was in progress"));
    }

    // --- Framing ---

    void frameAddsVersion()
    {
        const QJsonObject record{{QStringLiteral("type"), QStringLiteral("query")}};
        const auto framed = frame(record);
        QVERIFY(framed.size() > 4);

        quint32 length = 0;
        QDataStream header(framed);
        header.setByteOrder(QDataStream::BigEndian);
        header >> length;
        QCOMPARE(static_cast<int>(length), framed.size() - 4);

        const auto document = QJsonDocument::fromJson(framed.mid(4));
        QVERIFY(document.isObject());
        QCOMPARE(document.object().value(QStringLiteral("v")).toInt(), 1);
        QCOMPARE(document.object().value(QStringLiteral("type")).toString(), QStringLiteral("query"));
    }

    void deframerSplitsTwoRecordsFromOneBuffer()
    {
        const auto one = frame(QJsonObject{{QStringLiteral("type"), QStringLiteral("a")}});
        const auto two = frame(QJsonObject{{QStringLiteral("type"), QStringLiteral("b")}});

        Deframer deframer;
        deframer.feed(one + two);

        const auto first = deframer.next();
        QVERIFY(first.has_value());
        QCOMPARE(first->value(QStringLiteral("type")).toString(), QStringLiteral("a"));

        const auto second = deframer.next();
        QVERIFY(second.has_value());
        QCOMPARE(second->value(QStringLiteral("type")).toString(), QStringLiteral("b"));

        QVERIFY(!deframer.next().has_value());
        QVERIFY(!deframer.overflowed());
    }

    void deframerAssemblesOneRecordFromTwoChunks()
    {
        const auto whole = frame(QJsonObject{{QStringLiteral("type"), QStringLiteral("query")}});
        const auto splitPoint = whole.size() / 2;

        Deframer deframer;
        deframer.feed(whole.left(splitPoint));
        QVERIFY(!deframer.next().has_value());

        deframer.feed(whole.mid(splitPoint));
        const auto record = deframer.next();
        QVERIFY(record.has_value());
        QCOMPARE(record->value(QStringLiteral("type")).toString(), QStringLiteral("query"));
        QVERIFY(!deframer.overflowed());
    }

    void deframerSkipsNonObjectPayloadsAndCountsThem()
    {
        // Correctly framed, but not records: a JSON array and plain garbage.
        auto framePayload = [](const QByteArray &payload) -> QByteArray {
            QByteArray out;
            {
                QDataStream stream(&out, QIODevice::WriteOnly);
                stream.setByteOrder(QDataStream::BigEndian);
                stream << static_cast<quint32>(payload.size());
            }
            out.append(payload);
            return out;
        };
        const auto good = frame(QJsonObject{{QStringLiteral("type"), QStringLiteral("query")}});

        Deframer deframer;
        deframer.feed(framePayload("[1,2,3]") + framePayload("not json at all") + good);

        // next() moves past both bad payloads to the record behind them.
        const auto record = deframer.next();
        QVERIFY(record.has_value());
        QCOMPARE(record->value(QStringLiteral("type")).toString(), QStringLiteral("query"));
        QVERIFY(!deframer.next().has_value());
        QVERIFY(!deframer.overflowed());

        QCOMPARE(deframer.takeInvalidCount(), 2);
        QCOMPARE(deframer.takeInvalidCount(), 0); // taken means reset

        // A bad payload with nothing behind it is counted too.
        deframer.feed(framePayload("42"));
        QVERIFY(!deframer.next().has_value());
        QCOMPARE(deframer.takeInvalidCount(), 1);
    }

    void deframerOverflowsPastSixtyFourKiB()
    {
        const QJsonObject big{
            {QStringLiteral("type"), QStringLiteral("layout")},
            {QStringLiteral("padding"), QString(70 * 1024, QLatin1Char('x'))},
        };
        const auto framed = frame(big);
        QVERIFY(framed.size() > 64 * 1024);

        Deframer deframer;
        deframer.feed(framed);
        QVERIFY(!deframer.next().has_value());
        QVERIFY(deframer.overflowed());
    }
};

QTEST_GUILESS_MAIN(LayoutControlTest)

#include "LayoutControlTest.moc"
