// SPDX-FileCopyrightText: 2026 Steve Westers
// SPDX-License-Identifier: BSD-2-Clause
#include <QTest>

#include "MacCursorFeed.h"

using namespace KRdp::MacCursor;

namespace
{
RawCursor image(char fill, QPoint hotspot = QPoint(1, 1))
{
    RawCursor cursor;
    cursor.size = QSize(4, 4);
    cursor.rowBytes = 16;
    cursor.hotspot = hotspot;
    cursor.format = {PixelFormat::Order::Rgba, false};
    cursor.bytes = QByteArray(64, fill);
    return cursor;
}

class FakeReader : public CursorReader
{
public:
    QString name() const override { return QStringLiteral("fake"); }
    std::optional<quint64> changeCounter() override { return hasCounter ? std::optional<quint64>(counter) : std::nullopt; }
    std::optional<bool> visible() override { return isVisible; }
    std::optional<RawCursor> read() override
    {
        ++reads;
        return current;
    }
    void set(RawCursor next)
    {
        current = std::move(next);
        ++counter;
    }
    bool hasCounter = true;
    quint64 counter = 1;
    std::optional<bool> isVisible = true;
    std::optional<RawCursor> current = image('\x10');
    int reads = 0;
};
}

class MacCursorFeedTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void startReadsOnceAndSendsTheFirstShapeOnTheFirstPoll()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        const auto start = feed.start();
        QVERIFY(start.clientDrawn);
        QCOMPARE(start.logLine, QStringLiteral("Cursor: drawn by the client (source: fake)"));
        const auto first = feed.poll(0);
        QVERIFY(first);
        QCOMPARE(first->type, Shape::Type::Image);
        QVERIFY(!feed.poll(33)); // unchanged: nothing more
        QVERIFY(!feed.poll(66));
        QCOMPARE(reader.reads, 1); // the counter did not move, so no further read
    }
    void startFailureLeavesThePointerInThePicture()
    {
        FakeReader reader;
        reader.current.reset();
        CursorFeed feed(reader);
        const auto start = feed.start();
        QVERIFY(!start.clientDrawn);
        QCOMPARE(start.logLine, QStringLiteral("Cursor: in the picture (the cursor image cannot be read)"));
        QVERIFY(!feed.drawn());
        QVERIFY(!feed.poll(0));
        QVERIFY(!feed.takeGiveUp());
    }
    void startWithUnusableImageIsPictureMode()
    {
        FakeReader reader;
        reader.current = image('\x10');
        reader.current->rowBytes = 3;
        CursorFeed feed(reader);
        QVERIFY(!feed.start().clientDrawn);
    }
    void changeIsSentAndTheSameImageSetAgainIsDropped()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        reader.set(image('\x10')); // counter up, same pixels
        QVERIFY(!feed.poll(33));
        QCOMPARE(reader.reads, 2);
        reader.set(image('\x20'));
        const auto next = feed.poll(66);
        QVERIFY(next);
        QCOMPARE(uchar(next->pixels.at(0)), uchar(0x20));
    }
    void hotspotChangeCounts()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        reader.set(image('\x10', QPoint(2, 2)));
        const auto next = feed.poll(33);
        QVERIFY(next);
        QCOMPARE(next->hotspot, QPoint(2, 2));
    }
    void withoutACounterEveryPollReadsButOnlyChangesAreSent()
    {
        FakeReader reader;
        reader.hasCounter = false;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        QVERIFY(!feed.poll(33));
        QVERIFY(!feed.poll(66));
        QCOMPARE(reader.reads, 4); // start, three polls
        reader.current = image('\x30');
        QVERIFY(feed.poll(99));
    }
    void rateLimitKeepsTheLatest()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(1000));
        reader.set(image('\x20'));
        QVERIFY(!feed.poll(1005)); // 5 ms after the last send: held
        reader.set(image('\x30'));
        const auto later = feed.poll(1016);
        QVERIFY(later);
        QCOMPARE(uchar(later->pixels.at(0)), uchar(0x30)); // the latest, not the one in between
        QVERIFY(!feed.poll(1049));
    }
    void hiddenIsSentAfterTheDelayOnly()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        reader.isVisible = false;
        QVERIFY(!feed.poll(33));
        QVERIFY(!feed.poll(66)); // 33 ms hidden: the pointer may only be crossing something
        QVERIFY(!feed.poll(99));
        const auto hidden = feed.poll(140);
        QVERIFY(hidden);
        QCOMPARE(hidden->type, Shape::Type::Hidden);
        QVERIFY(!feed.poll(173));
    }
    void shortHideDoesNotBlink()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        reader.isVisible = false;
        QVERIFY(!feed.poll(33));
        reader.isVisible = true;
        QVERIFY(!feed.poll(66)); // visible again inside the delay: the client never saw a change
        QVERIFY(!feed.poll(200));
    }
    void visibleAgainResendsTheImage()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        reader.isVisible = false;
        feed.poll(33);
        QVERIFY(feed.poll(150)); // Hidden
        reader.isVisible = true;
        const auto back = feed.poll(183);
        QVERIFY(back);
        QCOMPARE(back->type, Shape::Type::Image);
    }
    void unknownVisibilityCountsAsVisible()
    {
        FakeReader reader;
        reader.isVisible.reset();
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        QVERIFY(!feed.poll(500));
    }
    void failuresForTwoSecondsGiveUpOnce()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        reader.current.reset();
        reader.set(image('\x10')); // counter moves so the feed reads
        reader.current.reset();
        qint64 now = 33;
        for (; now < 2033; now += 33) {
            QVERIFY(!feed.poll(now));
            QVERIFY2(!feed.takeGiveUp(), "gave up too early");
        }
        QVERIFY(!feed.poll(2100));
        QVERIFY(feed.takeGiveUp());
        QVERIFY(!feed.takeGiveUp()); // once
        QVERIFY(!feed.drawn());
        QVERIFY(!feed.poll(2200));
    }
    void aGoodReadResetsTheFailureClock()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        reader.set(image('\x20'));
        reader.current.reset();
        for (qint64 now = 33; now <= 1800; now += 33) QVERIFY(!feed.poll(now));
        reader.current = image('\x20'); // reads work again: the retry succeeds
        QVERIFY(feed.poll(1850));
        reader.set(image('\x40'));
        reader.current.reset();
        for (qint64 now = 1900; now <= 3700; now += 33) {
            feed.poll(now);
            QVERIFY(!feed.takeGiveUp()); // less than 2 s since the good read
        }
        QVERIFY(feed.drawn());
    }
    void noFlappingAfterGiveUp()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        reader.set(image('\x20'));
        reader.current.reset();
        for (qint64 now = 33; now < 2300; now += 33) feed.poll(now);
        QVERIFY(feed.takeGiveUp());
        reader.current = image('\x30'); // the reader works again
        reader.set(image('\x30'));
        for (qint64 now = 2400; now < 6000; now += 33) {
            QVERIFY(!feed.poll(now));
            QVERIFY(!feed.takeGiveUp());
        }
        QVERIFY(!feed.drawn());
    }
    void failuresWhileHiddenAreNotCounted()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        reader.isVisible = false;
        reader.current.reset();
        reader.set(image('\x10'));
        reader.current.reset();
        for (qint64 now = 33; now < 5000; now += 33) {
            feed.poll(now);
            QVERIFY(!feed.takeGiveUp());
        }
    }
    void hiddenAtStartIsNotTrusted()
    {
        FakeReader reader;
        reader.isVisible = false; // wrong, or true: the feed cannot tell
        CursorFeed feed(reader);
        QVERIFY(feed.start().clientDrawn);
        QVERIFY(feed.poll(0)); // the shape is sent
        for (qint64 now = 33; now < 3000; now += 33) QVERIFY(!feed.poll(now)); // and never replaced by Hidden
    }
    void hiddenNeverSeenVisibleIsNotTrusted()
    {
        FakeReader reader;
        reader.isVisible.reset(); // unknown first
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        reader.isVisible = false;
        for (qint64 now = 33; now < 3000; now += 33) QVERIFY(!feed.poll(now));
    }
    void hiddenIsTrustedOnceVisibleWasSeen()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        QVERIFY(!feed.poll(33)); // visible seen here
        reader.isVisible = false;
        qint64 now = 66;
        std::optional<Shape> sent;
        for (; now < 400 && !sent; now += 33) sent = feed.poll(now);
        QVERIFY(sent);
        QCOMPARE(sent->type, Shape::Type::Hidden);
    }
    // Helper rig: a trusted feed (visible seen), the image sent, then the Mac hides the cursor (typing) at 100 ms.
    void typingHidesAndAMoveShowsTheShapeWithinOneTick()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        QVERIFY(!feed.poll(33)); // visible seen
        reader.isVisible = false;
        std::optional<Shape> sent;
        qint64 now = 66;
        for (; now < 400 && !sent; now += 33) sent = feed.poll(now);
        QVERIFY(sent);
        QCOMPARE(sent->type, Shape::Type::Hidden);
        feed.notePointerMove(now); // the client moves the pointer; macOS still says hidden
        const auto shown = feed.poll(now + 33);
        QVERIFY(shown);
        QCOMPARE(shown->type, Shape::Type::Image);
        QVERIFY(!feed.poll(now + 66)); // and nothing more
    }
    void threeIdleSecondsWhileHiddenHideAgainAndAMoveShowsAgain()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        feed.poll(33);
        reader.isVisible = false;
        qint64 now = 66;
        for (; now < 400; now += 33) feed.poll(now);
        feed.notePointerMove(now);
        const qint64 moved = now;
        QVERIFY(feed.poll(now + 33)); // Image
        std::optional<Shape> hide;
        for (now = moved + 33; now < moved + CursorFeed::IdleHideMs - 40; now += 33) QVERIFY(!feed.poll(now)); // still shown while recent
        for (; now < moved + CursorFeed::IdleHideMs + 100 && !hide; now += 33) hide = feed.poll(now);
        QVERIFY(hide);
        QCOMPARE(hide->type, Shape::Type::Hidden);
        QVERIFY(now - moved >= CursorFeed::IdleHideMs);
        QVERIFY(!feed.poll(now + 33));
        feed.notePointerMove(now + 40);
        const auto again = feed.poll(now + 66);
        QVERIFY(again);
        QCOMPARE(again->type, Shape::Type::Image);
    }
    void movingWhileHiddenSendsEachShapeOnceNotEveryMove()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        feed.poll(33);
        reader.isVisible = false;
        qint64 now = 66;
        for (; now < 400; now += 33) feed.poll(now);
        int sent = 0;
        for (int cycle = 0; cycle < 3; ++cycle) {
            for (int i = 0; i < 30; ++i) { // a second of moves, one per tick
                feed.notePointerMove(now);
                if (feed.poll(now)) ++sent;
                now += 33;
            }
            for (qint64 end = now + 3300; now < end; now += 33) {
                if (const auto shape = feed.poll(now)) {
                    QCOMPARE(shape->type, Shape::Type::Hidden);
                    ++sent;
                }
            }
        }
        QCOMPARE(sent, 6); // an Image and a Hidden for each cycle, never one per move
    }
    void aVisibleReportResetsTheHiddenHandling()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        feed.poll(33);
        reader.isVisible = false;
        qint64 now = 66;
        for (; now < 400; now += 33) feed.poll(now);
        reader.isVisible = true;
        const auto back = feed.poll(now);
        QVERIFY(back);
        QCOMPARE(back->type, Shape::Type::Image);
        for (now += 33; now < 20000; now += 33) {
            if (now % 330 == 0) feed.notePointerMove(now);
            QVERIFY(!feed.poll(now)); // visible: nothing to do, whatever the moves
        }
    }
    void buttonPressesAreNotMovesAndTheFeedKnowsOnlyMoves()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        feed.poll(33);
        reader.isVisible = false;
        qint64 now = 66;
        std::optional<Shape> hidden;
        for (; now < 400 && !hidden; now += 33) hidden = feed.poll(now);
        QVERIFY(hidden);
        for (; now < 6000; now += 33) QVERIFY(!feed.poll(now)); // no notePointerMove was called: it stays hidden
    }
    void theLastImageIsSentAgainWhenTheReadFailsWhileHidden()
    {
        FakeReader reader;
        CursorFeed feed(reader);
        feed.start();
        feed.poll(0);
        feed.poll(33);
        reader.isVisible = false;
        reader.current.reset(); // the window server gives no image while the cursor is hidden
        reader.set(image('\x10'));
        reader.current.reset();
        qint64 now = 66;
        for (; now < 400; now += 33) feed.poll(now);
        feed.notePointerMove(now);
        const auto shown = feed.poll(now + 33);
        QVERIFY(shown);
        QCOMPARE(shown->type, Shape::Type::Image); // the last known shape
        QCOMPARE(uchar(shown->pixels.at(0)), uchar(0x10));
        for (now += 66; now < 8000; now += 33) {
            feed.notePointerMove(now);
            feed.poll(now);
            QVERIFY2(!feed.takeGiveUp(), "failures while hidden must not count");
        }
    }
    void hiddenNeverBelievedBeforeTheFirstVisibleStillHoldsWithMoves()
    {
        FakeReader reader;
        reader.isVisible = false;
        CursorFeed feed(reader);
        feed.start();
        QVERIFY(feed.poll(0));
        for (qint64 now = 33; now < 6000; now += 33) QVERIFY(!feed.poll(now));
    }
    void firstWorkingReaderFallsBackToThePublicOne()
    {
        auto privateReader = std::make_unique<FakeReader>();
        privateReader->current.reset();
        auto publicReader = std::make_unique<FakeReader>();
        publicReader->hasCounter = false;
        std::vector<std::unique_ptr<CursorReader>> readers;
        readers.push_back(std::move(privateReader));
        readers.push_back(std::move(publicReader));
        FirstWorkingReader both(std::move(readers));
        QVERIFY(both.read());
        QVERIFY(both.changeCounter()); // the private reader has a counter even though its read fails
    }
};

QTEST_GUILESS_MAIN(MacCursorFeedTest)
#include "MacCursorFeedTest.moc"
