// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL

#pragma once

#include "DeliveryStats.h"
#include "PipeWireRuntime.h"
#include "platform/MediaEndpoints.h"

#include <QByteArray>
#include <QMutex>
#include <QString>
#include <QVector>

#include <memory>

struct pw_stream;
struct pw_thread_loop;

namespace KRdp
{
/** Capture the desktop's default PipeWire sink monitor as 44.1 kHz stereo PCM.
 *
 * PipeWire invokes process() on an RT thread. The RDP session thread takes
 * complete PCM blocks with take(); it is the only thread that writes RDPSND.
 */
class PipeWireAudioPlayback : public AudioPlaybackSource
{
public:
    ~PipeWireAudioPlayback() override;
    bool start(const QString &targetSink) override;
    /**
     * Create a session-private PipeWire sink and make it the session's
     * default sink.  Applications started after this succeeds play only into
     * the RDP capture, not the physical speakers.  The preceding defaults
     * are restored by stop(), provided nobody changed them in the meantime.
     */
    bool startIsolated(const QString &id) override;
    void stop();
    QByteArray take() override;
    /// OPT-078: late takes, overflow drops and capture gaps (any thread). The connection shares its own counters so they
    /// outlive an endpoint that stopAsync() destroys on another thread.
    Stats::AudioFlow flow() const { return m_counters->flow(); }
    void setCounters(std::shared_ptr<Stats::AudioFlowCounters> counters) override { if (counters) m_counters = std::move(counters); }

    /**
     * Stop and destroy @p endpoint on a background thread.
     *
     * stop() of an isolated endpoint runs up to four synchronous pw-metadata
     * calls (1 s timeout each) plus two per moved stream, which must never
     * block the RDP session thread. The job owns the endpoint and nothing
     * else, so the caller may be destroyed immediately. Jobs run one at a
     * time, in submission order.
     */
    static void stopAsync(std::unique_ptr<PipeWireAudioPlayback> endpoint);
    /**
     * Wait for every stopAsync() job queued so far. Returns false on timeout.
     * A negative @p msecs waits without a deadline. Never call it from a
     * stopAsync() job.
     */
    static bool waitForPendingStops(int msecs = -1);

private:
    struct MovedStream {
        quint32 id = 0;
        QString previousTarget;
        QString previousType;
        bool hadPreviousTarget = false;
    };

    static void process(void *data);
    void process();
    void moveExistingPlaybackStreams();
    void restoreMovedPlaybackStreams();

    QMutex m_mutex;
    std::shared_ptr<Stats::AudioFlowCounters> m_counters = std::make_shared<Stats::AudioFlowCounters>();
    QByteArray m_pending;
    QString m_isolatedSinkName;
    QString m_previousDefaultSink;
    QString m_previousConfiguredSink;
    QVector<MovedStream> m_movedStreams;
    pw_thread_loop *m_loop = nullptr;
    pw_stream *m_stream = nullptr;
    PipeWireRuntime::Reference m_runtime;
};
}
