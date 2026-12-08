// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include <QMimeData>
#include <QSignalSpy>
#include <QTest>

#include "AbstractSession.h"
#include "PipeWireSession.h"

using namespace KRdp;

namespace
{
class FakeSession : public AbstractSession
{
public:
    QStringList calls;
    bool encoder = false;
    bool active = false;

    void start() override { calls << QStringLiteral("start"); }
    void setClipboardData(std::unique_ptr<QMimeData>) override {}
    void sendEvent(const std::shared_ptr<QEvent> &) override {}
    using AbstractSession::setRunningHardware;
    using AbstractSession::setStarted;

protected:
    bool hasEncoder() const override { return encoder; }
    bool encoderActive() const override { return active; }
    void startEncoder() override { calls << QStringLiteral("startEncoder"); }
    void stopEncoder() override { calls << QStringLiteral("stopEncoder"); }
    void applyVideoQuality(quint8 quality, bool changed) override { calls << QStringLiteral("quality %1 %2").arg(quality).arg(changed); }
    void applyVideoFrameRate(quint32 rate, bool changed) override { calls << QStringLiteral("rate %1 %2").arg(rate).arg(changed); }
    void applyVideoCodec(VideoCodec, bool changed) override { calls << QStringLiteral("codec %1").arg(changed); }
    void applyEncoderSettings(const CodecPolicy::EncoderSettings &, bool backendChanged) override
    {
        calls << QStringLiteral("settings %1").arg(backendChanged);
    }
};
}

class AbstractSessionHooksTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void withoutAnEncoderNoHookRuns()
    {
        FakeSession session;
        QSignalSpy errors(&session, &AbstractSession::error);
        session.setVideoQuality(50);
        session.setVideoFrameRate(30);
        session.setVideoCodec(VideoCodec::Avc444);
        session.setStreamingEnabled(true); // not started yet: start()
        session.setStarted(true);
        session.setStreamingEnabled(true);
        session.setStreamingEnabled(false);
        QCOMPARE(session.calls, QStringList{QStringLiteral("start")});
        QCOMPARE(session.videoCodec(), VideoCodec::Avc444);
        QVERIFY(!session.streamActive());
        QCOMPARE(errors.size(), 0);
    }

    void withAnEncoderTheHooksFollowTheState()
    {
        FakeSession session;
        session.encoder = true;
        session.active = true;
        session.setStreamingEnabled(true);
        session.setStarted(true);
        session.setStreamingEnabled(true);
        session.setStreamingEnabled(false);
        session.setVideoQuality(50);
        session.setVideoQuality(50);
        session.setVideoFrameRate(30);
        QCOMPARE(session.calls,
                 (QStringList{QStringLiteral("start"), QStringLiteral("startEncoder"), QStringLiteral("startEncoder"), QStringLiteral("stopEncoder"),
                              QStringLiteral("quality 50 1"), QStringLiteral("quality 50 0"), QStringLiteral("rate 30 1")}));
        QVERIFY(session.streamActive());
    }

    void onlyAnotherBackendCountsAsChanged()
    {
        FakeSession session;
        session.encoder = true;
        CodecPolicy::EncoderSettings settings;
        settings.hardware = false;
        session.setEncoderSettings(settings); // no encoder has reported yet
        session.setRunningHardware(true);
        session.setEncoderSettings(settings);
        session.setRunningHardware(false);
        session.setEncoderSettings(settings);
        QCOMPARE(session.calls, (QStringList{QStringLiteral("settings 0"), QStringLiteral("settings 1"), QStringLiteral("settings 0")}));
        QCOMPARE(session.encoderHardware(), std::optional<bool>(false));
    }

    void cursorConversionKeepsVisibility()
    {
        PipeWireCursor cursor;
        cursor.position = QPoint(3, 4);
        cursor.hotspot = QPoint(1, 2);
        // Generic lambdas: the stock KPipeWire cursor has no `visible`, and stays visible.
        bool expected = true;
        [&expected](auto &c) {
            if constexpr (requires { c.visible; }) {
                c.visible = false;
                expected = false;
            }
        }(cursor);
        const CursorSample sample = toCursorSample(cursor);
        QCOMPARE(sample.position, QPoint(3, 4));
        QCOMPARE(sample.hotspot, QPoint(1, 2));
        QCOMPARE(sample.visible, expected);
        QVERIFY(sample.texture.isNull());
        QVERIFY(CursorSample{}.visible);
    }
};

QTEST_GUILESS_MAIN(AbstractSessionHooksTest)
#include "AbstractSessionHooksTest.moc"
