// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QElapsedTimer>
#include <QObject>

#include <functional>
#include <memory>
#include <optional>

#include "EventPoster.h"
#include "InputEnvironment.h"
#include "InputPlanner.h"
#include "InputSink.h"

namespace KRdp
{
/**
 * The Mac worker's InputSink: plans each input, posts the events through an EventPoster, merges bursts of pointer motion
 * (one event per turn of the event loop), and logs what it refused without ever logging the input. Main thread only.
 */
class PlannedInputSink final : public QObject, public InputSink
{
public:
    using Clock = std::function<qint64()>;

    PlannedInputSink(std::unique_ptr<EventPoster> poster, std::shared_ptr<const InputEnvironment> environment,
                     const InputPlannerOptions &options = {}, Clock clock = {});
    ~PlannedInputSink() override;

    void inject(const ConsoleWorkerWire::Input &input, const QPointF &position) override;
    /** Posts the pending move, then releases every button and key still down. */
    void releaseAll() override;
    /** Destroys the poster (the login-window poster stops its helper in its destructor). Later input is dropped. */
    void close() override;

    static constexpr qint64 RefusalLogIntervalMs = 2000;

private:
    struct Throttle {
        qint64 lastMs = 0;
        bool logged = false;
        int count = 0; ///< refusals since the last line
    };

    void queueMove(const PlannedEvent &event);
    void flushMove();
    void noteRefusal(Refusal refusal, qint64 now);
    void noteLockedTyping(const InputContext &context, bool posted);
    QString secureText() const;

    std::unique_ptr<EventPoster> m_poster;
    std::shared_ptr<const InputEnvironment> m_environment;
    InputPlanner m_planner;
    QElapsedTimer m_elapsed;
    Clock m_clock;
    std::optional<PlannedEvent> m_pendingMove;
    bool m_flushQueued = false;
    bool m_lockedNoted = false;
    Throttle m_throttle[5]; ///< indexed by Refusal
};
}
