// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#include "PlannedInputSink.h"

#include <QDebug>

#include <utility>

namespace KRdp
{
namespace
{
using Type = ConsoleWorkerWire::Input::Type;

// Fixed phrases only: nothing here, or in any argument of a log call in this file, may come from the input.
const char *refusalText(Refusal refusal)
{
    switch (refusal) {
    case Refusal::LockedNonUsLayout:
        return "Key input refused: the Mac is locked and its keyboard layout is not U.S.";
    case Refusal::LockedUnicodeText:
        return "Text input refused: the Mac is locked and only U.S. keyboard keys are typed there";
    case Refusal::UnmappedKey:
        return "Key input dropped: the Mac has no equivalent key";
    case Refusal::UnsupportedInput:
    case Refusal::None:
        break;
    }
    return "Input dropped: this host does not support it";
}

bool isMove(const PlannedEvent &event)
{
    return event.kind == PlannedEvent::Kind::MouseMove || event.kind == PlannedEvent::Kind::MouseDrag;
}
}

PlannedInputSink::PlannedInputSink(std::unique_ptr<EventPoster> poster, std::shared_ptr<const InputEnvironment> environment,
                                   const InputPlannerOptions &options, Clock clock)
    : m_poster(std::move(poster))
    , m_environment(std::move(environment))
    , m_planner(options)
    , m_clock(std::move(clock))
{
    m_elapsed.start();
    if (!m_clock) m_clock = [this] { return m_elapsed.elapsed(); };
}

PlannedInputSink::~PlannedInputSink()
{
    releaseAll(); // nothing stays pressed on this Mac because the worker went away
}

QString PlannedInputSink::secureText() const
{
    return m_environment->secureInputEnabled() ? QStringLiteral("on") : QStringLiteral("off");
}

void PlannedInputSink::inject(const ConsoleWorkerWire::Input &input, const QPointF &position)
{
    const bool keyPress = input.type == Type::Key && input.eventType == QEvent::KeyPress;
    // The Mac's state is read for keys only: it costs a system call and only keys depend on it.
    const InputContext context = input.type == Type::Key ? m_environment->context() : InputContext{};
    const qint64 now = m_clock();
    const Plan plan = m_planner.plan(input, position, now, context);
    if (plan.refusal != Refusal::None) noteRefusal(plan.refusal, now);
    if (keyPress) noteLockedTyping(context, !plan.events.isEmpty());
    for (const PlannedEvent &event : plan.events) {
        if (isMove(event)) {
            queueMove(event);
        } else {
            flushMove(); // whatever comes next must not overtake the move before it
            if (m_poster) m_poster->post(event);
        }
    }
}

void PlannedInputSink::queueMove(const PlannedEvent &event)
{
    if (m_pendingMove && m_pendingMove->kind == event.kind && m_pendingMove->button == event.button && m_pendingMove->flags == event.flags) {
        m_pendingMove->point = event.point;
        m_pendingMove->delta += event.delta;
    } else {
        flushMove();
        m_pendingMove = event;
    }
    if (!m_flushQueued) {
        m_flushQueued = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_flushQueued = false;
                flushMove();
            },
            Qt::QueuedConnection);
    }
}

void PlannedInputSink::flushMove()
{
    if (!m_pendingMove) return;
    const PlannedEvent move = *std::exchange(m_pendingMove, std::nullopt);
    if (m_poster) m_poster->post(move);
}

void PlannedInputSink::releaseAll()
{
    flushMove();
    for (const PlannedEvent &event : m_planner.releaseAll()) {
        if (m_poster) m_poster->post(event);
    }
}

void PlannedInputSink::close()
{
    m_pendingMove.reset();
    m_poster.reset(); // an idle login-window helper must not outlive the login window
}

void PlannedInputSink::noteRefusal(Refusal refusal, qint64 now)
{
    Throttle &throttle = m_throttle[int(refusal)];
    ++throttle.count;
    if (throttle.logged && now - throttle.lastMs < RefusalLogIntervalMs) return;
    qWarning().noquote() << QStringLiteral("%1; secure input %2; %3 event(s) since the last line")
                                .arg(QString::fromLatin1(refusalText(refusal)), secureText())
                                .arg(throttle.count);
    throttle.count = 0;
    throttle.lastMs = now;
    throttle.logged = true;
}

void PlannedInputSink::noteLockedTyping(const InputContext &context, bool posted)
{
    if (!context.locked) {
        m_lockedNoted = false; // the next lock period gets its own line
        return;
    }
    if (!posted || m_lockedNoted) return;
    m_lockedNoted = true;
    qInfo().noquote() << QStringLiteral("Keyboard input while the Mac is locked; secure input %1").arg(secureText());
}
}
