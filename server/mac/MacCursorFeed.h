// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: LGPL-2.1-only OR LGPL-3.0-only OR LicenseRef-KDE-Accepted-LGPL
#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QImage>
#include <QPoint>
#include <QSize>
#include <QString>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "ConsoleWorkerWire.h"

/**
 * The Mac worker's cursor, as plain C++ (no macOS API, so the logic is tested on Linux too). A CursorReader is the thin part that
 * talks to macOS; a CursorFeed turns what it reads into ConsoleWorkerWire::CursorShape records at the right moments.
 */
namespace KRdp::MacCursor
{
using Shape = ConsoleWorkerWire::CursorShape;

/** How the four bytes of one pixel are laid out in memory, and whether the colour is already multiplied by alpha. */
struct PixelFormat {
    enum class Order { Rgba, Bgra, Argb };
    Order order = Order::Rgba;
    bool premultiplied = true;
};

/** A cursor image as macOS gave it: 8 bit, four bytes a pixel, rows \a rowBytes apart. */
struct RawCursor {
    QSize size;
    int rowBytes = 0;
    QByteArray bytes;
    QPoint hotspot;
    PixelFormat format;
};

namespace detail
{
/** \a value as an int when it is a finite number from 0 to 4096 (the guessed private signature may hand out anything), else nothing. */
inline std::optional<int> checkedInt(double value)
{
    if (!std::isfinite(value) || value < 0 || value > 4096) return std::nullopt;
    return int(value);
}

inline quint8 straight(quint8 colour, quint8 alpha)
{
    if (alpha == 0 || alpha == 255) return alpha == 0 ? 0 : colour;
    return quint8(std::min(255, (int(colour) * 255 + alpha / 2) / alpha));
}
}

/**
 * The wire format for \a raw: straight-alpha ARGB32 (QImage::Format_ARGB32), 4 * width bytes a row, at most
 * CursorShape::MaxDimension a side (a bigger cursor is scaled down, never sent oversized), the hotspot inside the image.
 * Nothing when the data cannot be a cursor (empty, rows too short, bytes missing).
 */
inline std::optional<Shape> toShape(const RawCursor &raw)
{
    const int width = raw.size.width();
    const int height = raw.size.height();
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) return std::nullopt;
    if (raw.rowBytes < width * 4) return std::nullopt;
    if (qint64(raw.bytes.size()) < qint64(raw.rowBytes) * (height - 1) + qint64(width) * 4) return std::nullopt;

    QImage image(width, height, QImage::Format_ARGB32);
    const auto *source = reinterpret_cast<const quint8 *>(raw.bytes.constData());
    for (int y = 0; y < height; ++y) {
        const quint8 *row = source + qsizetype(y) * raw.rowBytes;
        auto *out = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const quint8 *p = row + x * 4;
            quint8 r, g, b, a;
            switch (raw.format.order) {
            case PixelFormat::Order::Rgba: r = p[0]; g = p[1]; b = p[2]; a = p[3]; break;
            case PixelFormat::Order::Bgra: b = p[0]; g = p[1]; r = p[2]; a = p[3]; break;
            case PixelFormat::Order::Argb: a = p[0]; r = p[1]; g = p[2]; b = p[3]; break;
            }
            if (raw.format.premultiplied) {
                r = detail::straight(r, a);
                g = detail::straight(g, a);
                b = detail::straight(b, a);
            }
            out[x] = qRgba(r, g, b, a);
        }
    }
    QPoint hotspot = raw.hotspot;
    if (std::max(width, height) > Shape::MaxDimension) {
        const QImage scaled = image.scaled(Shape::MaxDimension, Shape::MaxDimension, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                  .convertToFormat(QImage::Format_ARGB32);
        hotspot = QPoint(qRound(double(hotspot.x()) * scaled.width() / width), qRound(double(hotspot.y()) * scaled.height() / height));
        image = scaled;
    }
    Shape shape;
    shape.type = Shape::Type::Image;
    shape.size = image.size();
    shape.hotspot = QPoint(std::clamp(hotspot.x(), 0, image.width() - 1), std::clamp(hotspot.y(), 0, image.height() - 1));
    shape.pixels.reserve(qsizetype(image.width()) * image.height() * 4);
    for (int y = 0; y < image.height(); ++y) {
        shape.pixels.append(reinterpret_cast<const char *>(image.constScanLine(y)), qsizetype(image.width()) * 4);
    }
    return shape;
}

/** What the worker needs from macOS. Everything may fail; a failure is an empty answer. */
class CursorReader
{
public:
    virtual ~CursorReader() = default;
    /** Which API the last successful read came from (for the log), or the first choice when none worked yet. */
    virtual QString name() const = 0;
    /** A number that changes when the cursor changes (it may also change when the same image is set again); none when there is no such call. */
    virtual std::optional<quint64> changeCounter() = 0;
    /** Whether macOS shows the cursor now; none when unknown (taken as visible). */
    virtual std::optional<bool> visible() = 0;
    /** The cursor image now; none when it cannot be read. */
    virtual std::optional<RawCursor> read() = 0;
};

/**
 * Tries \a readers in order for every read and uses the first that answers: the private window-server call first, the public AppKit
 * one when the private one is missing or fails. The change counter is the first reader's that has one.
 */
class FirstWorkingReader : public CursorReader
{
public:
    explicit FirstWorkingReader(std::vector<std::unique_ptr<CursorReader>> readers)
        : m_readers(std::move(readers))
    {
    }
    QString name() const override { return m_readers.empty() ? QStringLiteral("none") : m_readers[m_last]->name(); }
    std::optional<quint64> changeCounter() override
    {
        for (const auto &reader : m_readers) {
            if (const auto counter = reader->changeCounter()) return counter;
        }
        return std::nullopt;
    }
    std::optional<bool> visible() override
    {
        for (const auto &reader : m_readers) {
            if (const auto visible = reader->visible()) return visible;
        }
        return std::nullopt;
    }
    std::optional<RawCursor> read() override
    {
        for (size_t i = 0; i < m_readers.size(); ++i) {
            if (auto raw = m_readers[i]->read()) {
                m_last = i;
                return raw;
            }
        }
        return std::nullopt;
    }

private:
    std::vector<std::unique_ptr<CursorReader>> m_readers;
    size_t m_last = 0;
};

/**
 * Decides what cursor record goes to the broker and when. Driven by poll() about every PollMs with a monotonic clock in
 * milliseconds. start() reads once and says whether the client can draw the pointer; if reads then fail for GiveUpAfterMs in a
 * row, takeGiveUp() returns true once and the feed sends nothing more (no flapping back: the pointer stays in the picture).
 */
class CursorFeed
{
public:
    static constexpr qint64 PollMs = 33;
    /** The same hide delay as CursorTracker::HideDelayMs: a pointer that is hidden for a moment does not blink. */
    static constexpr qint64 HideDelayMs = 100;
    static constexpr qint64 GiveUpAfterMs = 2000;
    /** A "hidden" report that lasts this long while the client moved the pointer is taken as wrong. */
    static constexpr qint64 HiddenWithInputMs = 10000;

    struct Start {
        bool clientDrawn = false;
        QString logLine; ///< one Info line for the log, no pixel data
    };

    explicit CursorFeed(CursorReader &reader)
        : m_reader(reader)
    {
    }

    /** The test read. Success means the client draws the pointer; the first poll sends the shape. */
    Start start()
    {
        const auto counter = m_reader.changeCounter();
        const auto raw = m_reader.read();
        if (!raw) return {false, QStringLiteral("Cursor: in the picture (the cursor image cannot be read)")};
        const auto shape = toShape(*raw);
        if (!shape) return {false, QStringLiteral("Cursor: in the picture (the cursor image is unusable)")};
        m_image = *shape;
        m_hash = hashOf(*raw);
        m_counter = counter;
        m_state = State::Drawn;
        if (m_reader.visible().value_or(false)) m_visibleSeen = true; // a hidden answer at start is never believed
        return {true, QStringLiteral("Cursor: drawn by the client (source: %1)").arg(m_reader.name())};
    }

    /** The shape to send at \a nowMs, if one is due; it counts as sent. */
    std::optional<Shape> poll(qint64 nowMs)
    {
        if (m_state != State::Drawn) return std::nullopt;
        refresh(nowMs);
        if (m_state != State::Drawn) return std::nullopt;
        const auto wanted = desired(nowMs);
        if (!wanted || (m_sent && *m_sent == *wanted)) return std::nullopt;
        if (m_lastSentMs != std::numeric_limits<qint64>::min() && nowMs - m_lastSentMs < Shape::MinIntervalMs) return std::nullopt;
        m_sent = *wanted;
        m_lastSentMs = nowMs;
        return m_sent;
    }

    /** The client moved the pointer (the worker posted pointer input) at \a nowMs: a long "hidden" report with this is not believed. */
    void notePointerInput(qint64 nowMs) { m_lastInputMs = nowMs; }

    /** A one-time Info line when a hidden report was ignored, else nothing. */
    std::optional<QString> takeNote() { return std::exchange(m_note, std::nullopt); }

    /** True once, when reads have failed for GiveUpAfterMs: the worker sends Hidden and shows the pointer in the picture again. */
    bool takeGiveUp()
    {
        return std::exchange(m_giveUpPending, false);
    }

    /** The log line for the give-up (one per worker). */
    QString giveUpLine() const { return QStringLiteral("Cursor: back in the picture (the cursor image could not be read for 2 s)"); }

    bool drawn() const { return m_state == State::Drawn; }

private:
    enum class State { Off, Drawn, GaveUp };

    static QByteArray hashOf(const RawCursor &raw)
    {
        QCryptographicHash hash(QCryptographicHash::Md5);
        const int width = raw.size.width(), height = raw.size.height(), hx = raw.hotspot.x(), hy = raw.hotspot.y();
        const int head[] = {width, height, hx, hy, int(raw.format.order), raw.format.premultiplied};
        hash.addData(QByteArrayView(reinterpret_cast<const char *>(head), sizeof head));
        for (int y = 0; y < height; ++y) {
            const qsizetype start = qsizetype(y) * raw.rowBytes;
            if (start + qsizetype(width) * 4 > raw.bytes.size()) break;
            hash.addData(QByteArrayView(raw.bytes.constData() + start, qsizetype(width) * 4));
        }
        return hash.result();
    }

    void refresh(qint64 nowMs)
    {
        // Visibility is believed only after it was seen true once, and a hidden report that outlasts HiddenWithInputMs while the client
        // moved the pointer is dropped: a wrong "hidden" must never leave the session with no pointer anywhere.
        const auto visible = m_reader.visible();
        if (visible.value_or(false)) {
            m_visibleSeen = true;
            m_hiddenIgnored = false;
        }
        bool shown = visible.value_or(true) || !m_visibleSeen || m_hiddenIgnored;
        if (shown) {
            m_hiddenSinceMs = -1;
        } else {
            if (m_hiddenSinceMs < 0) m_hiddenSinceMs = nowMs;
            if (nowMs - m_hiddenSinceMs > HiddenWithInputMs && m_lastInputMs >= m_hiddenSinceMs) {
                m_hiddenIgnored = true;
                m_hiddenSinceMs = -1;
                shown = true;
                if (!std::exchange(m_noteLogged, true)) m_note = QStringLiteral("Cursor: hidden state ignored (pointer input while hidden)");
            }
        }
        const auto counter = m_reader.changeCounter();
        const bool changed = !counter || !m_counter || *counter != *m_counter || m_retry;
        if (!shown || !changed) {
            m_failingSinceMs = -1; // nothing was asked of the reader, so nothing failed
            return;
        }
        const auto raw = m_reader.read();
        const auto shape = raw ? toShape(*raw) : std::nullopt;
        if (!shape) {
            m_retry = true;
            if (m_failingSinceMs < 0) m_failingSinceMs = nowMs;
            if (nowMs - m_failingSinceMs >= GiveUpAfterMs) {
                m_state = State::GaveUp;
                m_giveUpPending = true;
            }
            return;
        }
        m_failingSinceMs = -1;
        m_retry = false;
        m_counter = counter;
        const QByteArray hash = hashOf(*raw);
        if (hash == m_hash) return; // the same picture set again
        m_hash = hash;
        m_image = *shape;
    }

    std::optional<Shape> desired(qint64 nowMs) const
    {
        if (m_hiddenSinceMs >= 0 && nowMs - m_hiddenSinceMs >= HideDelayMs) {
            Shape hidden;
            hidden.type = Shape::Type::Hidden;
            return hidden;
        }
        if (m_hiddenSinceMs >= 0) return m_sent; // inside the hide delay: keep what the client has
        return m_image;
    }

    CursorReader &m_reader;
    State m_state = State::Off;
    std::optional<Shape> m_image;
    QByteArray m_hash;
    std::optional<quint64> m_counter;
    std::optional<Shape> m_sent;
    qint64 m_lastSentMs = std::numeric_limits<qint64>::min();
    qint64 m_hiddenSinceMs = -1;
    qint64 m_failingSinceMs = -1;
    bool m_retry = false;
    bool m_visibleSeen = false;
    bool m_hiddenIgnored = false;
    bool m_noteLogged = false;
    std::optional<QString> m_note;
    qint64 m_lastInputMs = std::numeric_limits<qint64>::min();
    bool m_giveUpPending = false;
};
}
