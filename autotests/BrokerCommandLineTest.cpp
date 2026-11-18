// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

// OPT-084 X-A2: the command-line options both brokers share (BrokerCommandLine.h). The systemd units pass them, so the test
//  - parses the exact ExecStart argument lists of krdp-console-host.service.in and krdp-virtual-host.service.in through the
//    shared registration and parser (placeholders replaced by valid values), and requires that the unit and the parser name
//    the same options;
//  - compares --help of each route with the text captured from the mains before the options were shared (the fixtures omit
//    the "Usage:" line, which carries the executable name);
//  - checks the defaults and the refusals (the mains turn a nullopt into the Console's help-and-exit-1 or the Virtual
//    broker's message-and-exit-1).

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QTest>

#include "BrokerCommandLine.h"

using namespace KRdp;
using namespace KRdp::BrokerCommandLine;
using namespace Qt::StringLiterals;

namespace
{
QString readText(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// The Console's own options, as consolehost.cpp registers them.
QCommandLineOption workerOption()
{
    return QCommandLineOption(u"worker"_s, u"Installed farside-console-worker executable."_s, u"path"_s);
}
QCommandLineOption runtimeOption()
{
    return QCommandLineOption(u"runtime-directory"_s, u"Host-owned worker socket directory."_s, u"path"_s, u"/run/farside-console"_s);
}
QCommandLineOption vaapiOption()
{
    return QCommandLineOption(u"vaapi-driver"_s, u"VaapiDriverMode for the capture workers: auto, off, radeonsi, iHD or i965."_s, u"mode"_s, u"auto"_s);
}

void registerRoute(QCommandLineParser &parser, Route route)
{
    if (route == Route::Console) {
        parser.setApplicationDescription(u"Persistent physical-console RDP host."_s);
    } else {
        parser.setApplicationDescription(u"Persistent virtual-desktop RDP broker; does not attach to the physical console."_s);
    }
    parser.addHelpOption();
    if (route == Route::Console) {
        parser.addOption(workerOption());
        addCommonOptions(parser, route, {runtimeOption()});
        parser.addOption(vaapiOption());
    } else {
        addCommonOptions(parser, route);
    }
}

/// A valid value for each option the units pass.
QString valueFor(const QString &option, Route route)
{
    static const QHash<QString, QString> values{
        {u"worker"_s, u"/usr/bin/farside-console-worker"_s},
        {u"certificate"_s, u"/etc/farside/test.crt"_s},
        {u"certificate-key"_s, u"/etc/farside/test.key"_s},
        {u"address"_s, u"0.0.0.0"_s},
        {u"quality"_s, u"80"_s},
        {u"client-quality-max"_s, u"0"_s},
        {u"adaptive-quality"_s, u"false"_s},
        {u"prefer-audio-quality"_s, u"false"_s},
        {u"standard-client-media"_s, u"true"_s},
        {u"camera-loopback-device"_s, u"none"_s},
        {u"software-encoding"_s, u"auto"_s},
        {u"software-avc"_s, u"auto"_s},
        {u"software-hevc"_s, u"auto"_s},
        {u"software-av1"_s, u"auto"_s},
        {u"av1-tiles"_s, u"auto"_s},
        {u"clipboard-direction"_s, u"both"_s},
        {u"clipboard-files"_s, u"both"_s},
        {u"clipboard-file-max-rate"_s, u"auto"_s},
        {u"clipboard-file-min-free"_s, u"0"_s},
        {u"vaapi-driver"_s, u"auto"_s},
    };
    if (option == u"port"_s) return route == Route::Console ? u"3391"_s : u"3395"_s;
    return values.value(option);
}

/// The arguments after the broker's executable name on the unit's ExecStart line.
QStringList execStartArguments(const QString &unitText, const QString &executable)
{
    for (const QString &line : unitText.split(u'\n')) {
        if (!line.startsWith(u"ExecStart="_s)) continue;
        const int at = line.indexOf(executable + u' ');
        if (at < 0) continue;
        return line.mid(at + executable.size() + 1).split(u' ', Qt::SkipEmptyParts);
    }
    return {};
}
}

class BrokerCommandLineTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void units_data()
    {
        QTest::addColumn<int>("route");
        QTest::addColumn<QString>("unit");
        QTest::addColumn<QString>("executable");
        QTest::newRow("console") << int(Route::Console) << u"krdp-console-host.service.in"_s << u"farside-console-host"_s;
        QTest::newRow("virtual") << int(Route::Virtual) << u"krdp-virtual-host.service.in"_s << u"farside-virtual-host"_s;
    }

    /// The unit's ExecStart arguments go through the shared parser: every option is known, every value valid, and the unit passes
    /// every registered option (except --authentication-policy, which both units leave at its default).
    void units()
    {
        QFETCH(int, route);
        QFETCH(QString, unit);
        QFETCH(QString, executable);
        const QString unitText = readText(QStringLiteral(SERVER_SOURCE_DIR "/") + unit);
        QVERIFY2(!unitText.isEmpty(), qPrintable(unit));
        const QStringList raw = execStartArguments(unitText, executable);
        QVERIFY2(raw.size() >= 20, qPrintable(raw.join(u' ')));

        QStringList arguments{u"farside-test"_s};
        QStringList passed;
        for (int i = 0; i < raw.size(); ++i) {
            if (raw[i].startsWith(u"--"_s)) {
                const QString name = raw[i].mid(2);
                passed.append(name);
                QVERIFY2(i + 1 < raw.size(), qPrintable(raw[i]));
                const QString placeholder = raw[i + 1];
                // A value is either a ${FARSIDE_...} placeholder or a literal (--runtime-directory /run/farside-console).
                const QString value = placeholder.startsWith(u"${FARSIDE_"_s) ? valueFor(name, Route(route)) : placeholder;
                QVERIFY2(!value.isEmpty(), qPrintable(name));
                arguments << raw[i] << value;
                ++i;
            } else {
                QFAIL(qPrintable(u"a stray ExecStart word: "_s + raw[i]));
            }
        }

        QCommandLineParser parser;
        registerRoute(parser, Route(route));
        QVERIFY2(parser.parse(arguments), qPrintable(parser.errorText()));
        QVERIFY(parser.positionalArguments().isEmpty());
        QVERIFY(parser.unknownOptionNames().isEmpty());

        // The unit and the parser name the same options.
        QSet<QString> unitNames(passed.cbegin(), passed.cend());
        QSet<QString> expected{u"certificate"_s, u"certificate-key"_s, u"address"_s, u"port"_s, u"quality"_s, u"client-quality-max"_s,
                               u"adaptive-quality"_s, u"prefer-audio-quality"_s, u"standard-client-media"_s, u"camera-loopback-device"_s,
                               u"software-encoding"_s, u"software-avc"_s, u"software-hevc"_s, u"software-av1"_s, u"av1-tiles"_s,
                               u"clipboard-direction"_s, u"clipboard-files"_s, u"clipboard-file-max-rate"_s, u"clipboard-file-min-free"_s};
        if (Route(route) == Route::Console) expected |= QSet<QString>{u"worker"_s, u"runtime-directory"_s, u"vaapi-driver"_s};
        QCOMPARE(unitNames, expected);
        QCOMPARE(passed.size(), unitNames.size()); // none twice

        const auto common = parseCommonOptions(parser);
        QVERIFY(common.has_value());
        QCOMPARE(common->certificate, u"/etc/farside/test.crt"_s);
        QCOMPARE(common->certificateKey, u"/etc/farside/test.key"_s);
        QCOMPARE(common->address, u"0.0.0.0"_s);
        QCOMPARE(common->port, Route(route) == Route::Console ? quint16(3391) : quint16(3395));
        QCOMPARE(common->quality, 80);
        QCOMPARE(common->clientQualityMax, 0);
        QVERIFY(!common->adaptiveQuality);
        QVERIFY(!common->preferAudioQuality);
        QVERIFY(common->standardClientMedia);
        QCOMPARE(common->cameraLoopbackDevice, u"none"_s);
        QCOMPARE(common->clipboardFileMaxRate, u"auto"_s);
        QCOMPARE(common->clipboardFileMinFreeText, u"0"_s);
        QVERIFY(common->clipboardFileCeiling == ClipboardFilePacing::Ceiling::none());
        QCOMPARE(common->clipboardFileMinFree, quint64(0));
        QCOMPARE(parser.value(u"authentication-policy"_s), u"/etc/farside/authentication.json"_s);
        QVERIFY(!parser.isSet(u"authentication-policy"_s));
    }

    void helpTextIsUnchanged_data()
    {
        QTest::addColumn<int>("route");
        QTest::addColumn<QString>("fixture");
        QTest::newRow("console") << int(Route::Console) << u"broker-console-help.txt"_s;
        QTest::newRow("virtual") << int(Route::Virtual) << u"broker-virtual-help.txt"_s;
    }
    void helpTextIsUnchanged()
    {
        QFETCH(int, route);
        QFETCH(QString, fixture);
        QCommandLineParser parser;
        registerRoute(parser, Route(route));
        QString help = parser.helpText();
        help = help.mid(help.indexOf(u'\n') + 1); // drop "Usage: <executable> [options]"
        const QString golden = readText(QStringLiteral(FIXTURE_DIR "/") + fixture);
        QVERIFY(!golden.isEmpty());
        QCOMPARE(help, golden);
    }

    void defaultsAreValid_data()
    {
        QTest::addColumn<int>("route");
        QTest::addColumn<quint16>("port");
        QTest::newRow("console") << int(Route::Console) << quint16(3389);
        QTest::newRow("virtual") << int(Route::Virtual) << quint16(3395);
    }
    /// With only the mandatory TLS paths given, every default passes (the port defaults differ per route, as before).
    void defaultsAreValid()
    {
        QFETCH(int, route);
        QFETCH(quint16, port);
        QCommandLineParser parser;
        registerRoute(parser, Route(route));
        QVERIFY(parser.parse({u"farside-test"_s, u"--certificate"_s, u"/etc/farside/a.crt"_s, u"--certificate-key"_s, u"/etc/farside/a.key"_s}));
        const auto common = parseCommonOptions(parser);
        QVERIFY(common);
        QCOMPARE(common->port, port);
        QCOMPARE(common->address, u"0.0.0.0"_s);
        QCOMPARE(common->quality, 80);
        QCOMPARE(common->clientQualityMax, 0);
        QVERIFY(!common->adaptiveQuality);
        QVERIFY(!common->preferAudioQuality);
        QVERIFY(common->standardClientMedia);
        QCOMPARE(common->cameraLoopbackDevice, u"none"_s);
        QCOMPARE(common->softwareEncoding, CodecPolicy::SoftwareEncoding::Auto);
        QCOMPARE(common->av1Tiles, u"auto"_s);
        QCOMPARE(common->clipboardDirection, ConsoleClipboardPolicy::Direction::Both);
        QCOMPARE(common->clipboardFiles, ConsoleClipboardPolicy::Direction::Both);
    }

    void refusals_data()
    {
        QTest::addColumn<QStringList>("arguments");
        QTest::newRow("port 0") << QStringList{u"--port"_s, u"0"_s};
        QTest::newRow("port text") << QStringList{u"--port"_s, u"http"_s};
        QTest::newRow("port too large") << QStringList{u"--port"_s, u"65536"_s};
        QTest::newRow("quality 101") << QStringList{u"--quality"_s, u"101"_s};
        QTest::newRow("quality -1") << QStringList{u"--quality"_s, u"-1"_s};
        QTest::newRow("quality text") << QStringList{u"--quality"_s, u"high"_s};
        QTest::newRow("client max 101") << QStringList{u"--client-quality-max"_s, u"101"_s};
        QTest::newRow("adaptive yes") << QStringList{u"--adaptive-quality"_s, u"yes"_s};
        QTest::newRow("audio priority True") << QStringList{u"--prefer-audio-quality"_s, u"True"_s};
        QTest::newRow("media 1") << QStringList{u"--standard-client-media"_s, u"1"_s};
        QTest::newRow("camera relative") << QStringList{u"--camera-loopback-device"_s, u"video0"_s};
        QTest::newRow("software encoding") << QStringList{u"--software-encoding"_s, u"always"_s};
        QTest::newRow("software avc") << QStringList{u"--software-avc"_s, u"never"_s};
        QTest::newRow("software hevc") << QStringList{u"--software-hevc"_s, u"last-resort"_s};
        QTest::newRow("software av1") << QStringList{u"--software-av1"_s, u"x"_s};
        QTest::newRow("clipboard direction") << QStringList{u"--clipboard-direction"_s, u"both,off"_s};
        QTest::newRow("clipboard files") << QStringList{u"--clipboard-files"_s, u"on"_s};
        QTest::newRow("file rate too high") << QStringList{u"--clipboard-file-max-rate"_s, u"1001"_s};
        QTest::newRow("file reserve") << QStringList{u"--clipboard-file-min-free"_s, u"2GB"_s};
    }
    /// A value either broker's own checks refuse makes the shared parse return nullopt (the main then prints its refusal).
    void refusals()
    {
        QFETCH(QStringList, arguments);
        for (const Route route : {Route::Console, Route::Virtual}) {
            QCommandLineParser parser;
            registerRoute(parser, route);
            QStringList all{u"farside-test"_s, u"--certificate"_s, u"/etc/farside/a.crt"_s, u"--certificate-key"_s, u"/etc/farside/a.key"_s};
            all += arguments;
            QVERIFY(parser.parse(all));
            QVERIFY2(!parseCommonOptions(parser).has_value(), qPrintable(arguments.join(u' ')));
        }
    }

    void acceptedValues()
    {
        QCommandLineParser parser;
        registerRoute(parser, Route::Virtual);
        QVERIFY(parser.parse({u"farside-test"_s, u"--quality"_s, u"0"_s, u"--client-quality-max"_s, u"100"_s, u"--adaptive-quality"_s, u"true"_s,
                              u"--prefer-audio-quality"_s, u"true"_s, u"--camera-loopback-device"_s, u"/dev/video10"_s, u"--software-encoding"_s,
                              u"prefer"_s, u"--clipboard-direction"_s, u"off"_s, u"--clipboard-files"_s, u"client-to-host"_s,
                              u"--clipboard-file-max-rate"_s, u"balanced"_s, u"--clipboard-file-min-free"_s, u"8G"_s, u"--port"_s, u"65535"_s}));
        const auto common = parseCommonOptions(parser);
        QVERIFY(common);
        QCOMPARE(common->quality, 0);
        QCOMPARE(common->clientQualityMax, 100);
        QVERIFY(common->adaptiveQuality);
        QVERIFY(common->preferAudioQuality);
        QCOMPARE(common->cameraLoopbackDevice, u"/dev/video10"_s);
        QCOMPARE(common->softwareEncoding, CodecPolicy::SoftwareEncoding::Prefer);
        QCOMPARE(common->clipboardDirection, ConsoleClipboardPolicy::Direction::Off);
        QCOMPARE(common->clipboardFiles, ConsoleClipboardPolicy::Direction::ClientToHost);
        QVERIFY(common->clipboardFileCeiling == ClipboardFilePacing::Ceiling::balanced());
        QCOMPARE(common->clipboardFileMinFree, quint64(8) << 30);
        QCOMPARE(common->port, quint16(65535));
    }
};

QTEST_MAIN(BrokerCommandLineTest)
#include "BrokerCommandLineTest.moc"
