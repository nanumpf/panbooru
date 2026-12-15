#include "swipetracker.h"
#include "trackpadfingers.h"

#include <QSignalSpy>
#include <QtTest>

namespace {

constexpr int Begin = Qt::ScrollBegin;
constexpr int Update = Qt::ScrollUpdate;
constexpr int End = Qt::ScrollEnd;
constexpr int Momentum = Qt::ScrollMomentum;

struct Clock
{
    double now = 1000;
};

// Feeds one gesture: Begin, one Update per dx (msPerEvent apart), then End unless `end` is false.
void drag(SwipeTracker &t, Clock &c, const QList<double> &dxs, double msPerEvent,
          bool inverted = true, bool end = true)
{
    t.feed(Begin, 0, 0, inverted, c.now);
    for (double dx : dxs) {
        c.now += msPerEvent;
        t.feed(Update, dx, 0, inverted, c.now);
    }
    if (end) {
        c.now += msPerEvent;
        t.feed(End, 0, 0, inverted, c.now);
    }
}

QList<double> repeat(double dx, int n)
{
    return QList<double>(n, dx);
}

} // namespace

class TstSwipeTracker : public QObject
{
    Q_OBJECT
private:
    static void setup(SwipeTracker &t)
    {
        t.setWidth(1000);
        t.setCanPrevious(true);
        t.setCanNext(true);
    }
private slots:
    void locksHorizontal()
    {
        SwipeTracker t;
        setup(t);
        Clock c;
        drag(t, c, {10}, 10, true, false);
        QVERIFY(t.dragging());
        QCOMPARE(t.offset(), 10.0);
    }
    void locksVertical()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        QVERIFY(t.feed(Begin, 0, 0, true, 0));
        QVERIFY(t.feed(Update, 2, 10, true, 10));
        QVERIFY(t.feed(Update, 50, 0, true, 20));
        QVERIFY(!t.dragging());
        QCOMPARE(t.offset(), 0.0);
        QVERIFY(t.feed(End, 0, 0, true, 30));
        QCOMPARE(released.count(), 0);
    }
    void followsFingersWhenNotInverted()
    {
        SwipeTracker t;
        setup(t);
        Clock c;
        drag(t, c, {-10}, 10, false, false);
        QCOMPARE(t.offset(), 10.0);
    }
    void distanceCommit()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-10, 40), 40);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 1);
        drag(t, c, repeat(10, 40), 40);
        QCOMPARE(released.count(), 2);
        QCOMPARE(released.at(1).at(0).toInt(), -1);
        drag(t, c, repeat(-10, 30), 40);
        QCOMPARE(released.count(), 3);
        QCOMPARE(released.at(2).at(0).toInt(), 0);
        QCOMPARE(t.offset(), 0.0);
        QVERIFY(!t.dragging());
    }
    void releasedBeforeTheDragEnds()
    {
        // The viewer starts its slide from `released`; `dragging` must not drop first, or the
        // swipe neighbor vanishes and comes back within the same event.
        SwipeTracker t;
        setup(t);
        QList<bool> draggingAtRelease;
        QList<double> offsetAtRelease;
        connect(&t, &SwipeTracker::released, &t, [&] {
            draggingAtRelease.append(t.dragging());
            offsetAtRelease.append(t.offset());
        });
        QSignalSpy draggingChanged(&t, &SwipeTracker::draggingChanged);
        Clock c;
        drag(t, c, repeat(-10, 40), 40);
        QCOMPARE(draggingAtRelease, QList<bool>{true});
        QVERIFY(offsetAtRelease.at(0) < 0);
        QCOMPARE(draggingChanged.count(), 2); // on at the lock, off after `released`
        QVERIFY(!t.dragging());
        QCOMPARE(t.offset(), 0.0);
    }
    void flickCommit()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-15, 3), 8);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 1);
        QVERIFY(released.at(0).at(1).toDouble() < -0.5);
    }
    void slowShortCancels()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-3, 10), 50);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 0);
    }
    void rubberBandWithoutNeighbor()
    {
        SwipeTracker t;
        setup(t);
        t.setCanNext(false);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-10, 10), 10, true, false);
        QCOMPARE(t.offset(), -30.0);
        for (int i = 0; i < 60; ++i) {
            c.now += 5;
            t.feed(Update, -20, 0, true, c.now);
        }
        c.now += 5;
        t.feed(End, 0, 0, true, c.now);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 0);
        // The other direction is unaffected.
        drag(t, c, repeat(10, 10), 10, true, false);
        QCOMPARE(t.offset(), 100.0);
    }
    void momentumEndsGesture()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-10, 40), 20, true, false);
        c.now += 10;
        QVERIFY(t.feed(Momentum, -5, 0, true, c.now));
        c.now += 10;
        t.feed(Momentum, -5, 0, true, c.now);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 1);
    }
    void momentumAfterReleaseIgnored()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-10, 40), 40);
        QCOMPARE(released.count(), 1);
        for (int i = 0; i < 10; ++i) {
            c.now += 10;
            QVERIFY(t.feed(Momentum, -8, 0, true, c.now));
        }
        QCOMPARE(t.offset(), 0.0);
        QVERIFY(!t.dragging());
        QCOMPARE(released.count(), 1);
    }
    void beginWhileBusyIgnored()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        t.setBusy(true);
        drag(t, c, repeat(-10, 40), 20, true, false);
        QCOMPARE(t.offset(), 0.0);
        // Busy ends mid-gesture: the rest of that gesture is still ignored.
        t.setBusy(false);
        c.now += 20;
        t.feed(Update, -10, 0, true, c.now);
        t.feed(End, 0, 0, true, c.now + 20);
        QCOMPARE(released.count(), 0);
        QCOMPARE(t.offset(), 0.0);
        drag(t, c, repeat(-10, 40), 40);
        QCOMPARE(released.count(), 1);
    }
    void cancelDropsGesture()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        drag(t, c, repeat(-10, 20), 20, true, false);
        t.cancel();
        QCOMPARE(t.offset(), 0.0);
        QVERIFY(!t.dragging());
        c.now += 20;
        t.feed(Update, -10, 0, true, c.now);
        t.feed(End, 0, 0, true, c.now + 20);
        QCOMPARE(t.offset(), 0.0);
        QCOMPARE(released.count(), 0);
    }
    void gainScalesOffset()
    {
        SwipeTracker t;
        setup(t);
        t.setGain(2.5);
        Clock c;
        // The axis still locks on finger travel: 6 px is not enough.
        drag(t, c, {6}, 10, true, false);
        QVERIFY(!t.dragging());
        c.now += 10;
        t.feed(Update, 4, 0, true, c.now);
        QVERIFY(t.dragging());
        QCOMPARE(t.offset(), 25.0);
        // Rubber band applies on top of the gain.
        t.cancel();
        t.setCanNext(false);
        drag(t, c, {-10}, 10, true, false);
        QCOMPARE(t.offset(), -7.5);
    }
    void offsetEasesIntoLanding()
    {
        SwipeTracker t;
        setup(t); // width 1000 = the distance to the neighbor's landing spot
        t.setGain(2);
        Clock c;
        // Linear up to 90 % of the way.
        drag(t, c, repeat(-45, 10), 8, true, false);
        QCOMPARE(t.offset(), -900.0);
        // Then ever slower into the landing spot, never past it.
        double last = t.offset();
        for (int i = 0; i < 20; ++i) {
            c.now += 8;
            t.feed(Update, -30, 0, true, c.now);
            QVERIFY(t.offset() < last);
            QVERIFY(t.offset() > -1000);
            last = t.offset();
        }
        QVERIFY(last < -999);
        // Turning back follows the fingers at once, at the gain.
        c.now += 8;
        t.feed(Update, 10, 0, true, c.now);
        QVERIFY(qAbs(t.offset() - (last + 20)) < 1e-9);
        // The other way the same.
        drag(t, c, repeat(30, 60), 8, true, false);
        QVERIFY(t.offset() > 999 && t.offset() < 1000);
    }
    void fingersDriveOffset()
    {
        SwipeTracker t;
        setup(t);
        t.setGain(2);
        QCOMPARE(t.fingerScale(), 7.0);
        t.feed(Begin, 0, 0, true, 0);
        t.feed(Update, -40, 0, true, 8); // locks horizontal from the scroll delta
        QCOMPARE(t.offset(), -80.0);
        t.fingerTravel(-10, 16); // 10 mm x 7 px/mm x gain 2
        QCOMPARE(t.offset(), -220.0);
        // Once fingers report, scroll deltas no longer move the post.
        t.feed(Update, -40, 0, true, 24);
        QCOMPARE(t.offset(), -220.0);
        t.fingerTravel(5, 32);
        QCOMPARE(t.offset(), -150.0);
    }
    void fingersIgnoredWhenIdle()
    {
        SwipeTracker t;
        setup(t);
        t.fingerTravel(-10, 0);
        QCOMPARE(t.offset(), 0.0);
        QVERIFY(!t.dragging());
        // Nor after a gesture was released (its inertia, panning, resting fingers).
        Clock c;
        drag(t, c, repeat(-10, 40), 40);
        t.fingerTravel(-10, c.now + 10);
        QCOMPARE(t.offset(), 0.0);
    }
    void fingersBeforeLockKeepVertical()
    {
        SwipeTracker t;
        setup(t);
        t.feed(Begin, 0, 0, true, 0);
        t.fingerTravel(-0.5, 4);
        t.feed(Update, 0, 20, true, 8);
        QVERIFY(!t.dragging());
        QCOMPARE(t.offset(), 0.0);
    }
    void fingersFlickCommits()
    {
        SwipeTracker t;
        setup(t);
        t.setGain(2);
        QSignalSpy released(&t, &SwipeTracker::released);
        t.feed(Begin, 0, 0, true, 0);
        t.feed(Update, -10, 0, true, 8);
        t.fingerTravel(-3, 16);
        t.fingerTravel(-3, 24);
        t.fingerTravel(-3, 32);
        t.feed(End, 0, 0, true, 40);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 1);
    }
    void fingersStopFallsBackToScroll()
    {
        SwipeTracker t;
        setup(t);
        t.feed(Begin, 0, 0, true, 0);
        t.feed(Update, -10, 0, true, 8);
        t.fingerTravel(-10, 16); // offset -10 - 70
        QCOMPARE(t.offset(), -80.0);
        t.feed(Update, -10, 0, true, 50); // fingers reported recently: ignored
        QCOMPARE(t.offset(), -80.0);
        t.feed(Update, -10, 0, true, 200); // no finger data for a while: scroll moves it again
        QCOMPARE(t.offset(), -90.0);
    }
    void fingersBeforeLockReplaceScroll()
    {
        SwipeTracker t;
        setup(t);
        t.feed(Begin, 0, 0, true, 0);
        t.feed(Update, -5, 0, true, 4); // undecided; then the fingers report the same motion
        t.fingerTravel(-2, 8);
        QCOMPARE(t.offset(), -14.0); // not -19: the scroll's share is not counted twice
        QVERIFY(t.dragging());
    }
    // macOS, after a fast swipe (logged on the owner's trackpad, 2026-12-15): ScrollEnd releases
    // the swipe, then the momentum starts as a new gesture (ScrollBegin carrying a delta) while
    // the lifting fingers still report travel, then ScrollMomentum. That is no second swipe.
    void momentumBeginIsNoSwipe()
    {
        SwipeTracker t;
        setup(t);
        t.setGain(2);
        QSignalSpy released(&t, &SwipeTracker::released);
        t.feed(Begin, -1, 0, true, 0);
        t.feed(Update, -10, 0, true, 8);
        for (int i = 1; i <= 20; ++i)
            t.fingerTravel(-3, 8 + 8 * i);
        t.feed(End, 0, 0, true, 176);
        t.feed(End, 0, 0, true, 176);
        QCOMPARE(released.count(), 1);
        t.feed(Begin, -54, 0, true, 184);
        t.fingerTravel(-2, 190); // the fingers lifting
        t.fingerTravel(-2, 193);
        QVERIFY(!t.dragging());
        QCOMPARE(t.offset(), 0.0);
        for (int i = 0; i < 10; ++i)
            t.feed(Momentum, -63 + i, 0, true, 198 + 8 * i);
        t.feed(End, 0, 0, true, 300);
        QCOMPARE(released.count(), 1);
        QVERIFY(!t.dragging());
    }
    // A real swipe whose fingers report before its first scroll update locks with that update,
    // counting the fingers' travel.
    void fingersBeforeTheFirstUpdateWait()
    {
        SwipeTracker t;
        setup(t);
        t.feed(Begin, 0, 0, true, 0);
        t.fingerTravel(-3, 4);
        QVERIFY(!t.dragging());
        t.feed(Update, -2, 0, true, 8);
        QVERIFY(t.dragging());
        QCOMPARE(t.offset(), -21.0);
    }
    void trackpadCentroidTravel()
    {
        TrackpadFingers f;
        QSignalSpy moved(&f, &TrackpadFingers::moved);
        f.touches(2, 0.50, 100, 0); // fingers land: baseline only
        QCOMPARE(moved.count(), 0);
        f.touches(2, 0.45, 100, 8); // 5 % of 100 mm to the left
        QCOMPARE(moved.count(), 1);
        QVERIFY(qAbs(moved.at(0).at(0).toDouble() + 5.0) < 1e-9);
        QCOMPARE(moved.at(0).at(1).toDouble(), 8.0);
        f.touches(3, 0.60, 100, 16); // a third finger lands: rebase, no jump
        QCOMPARE(moved.count(), 1);
        f.touches(3, 0.62, 100, 24);
        QCOMPARE(moved.count(), 2);
        QVERIFY(qAbs(moved.at(1).at(0).toDouble() - 2.0) < 1e-9);
        f.touches(0, 0, 100, 32); // all lifted
        f.touches(2, 0.10, 100, 40); // land elsewhere: baseline again
        QCOMPARE(moved.count(), 2);
        f.touches(2, 0.20, 0, 48); // unknown device width: nothing reported
        QCOMPARE(moved.count(), 2);
    }
    void fingerSpeedBoostCapped()
    {
        auto run = [](double mmPerEvent, double msPerEvent) {
            SwipeTracker t;
            t.setWidth(100000); // stay in the linear stretch
            t.setCanPrevious(true);
            t.setCanNext(true);
            t.feed(Begin, 0, 0, true, 0);
            t.feed(Update, 0, 0, true, 0); // a real gesture scrolls as well
            double now = 0;
            for (int i = 0; i < 40; ++i) {
                now += msPerEvent;
                t.fingerTravel(-mmPerEvent, now);
            }
            // px per mm over the last event, relative to the plain 7 px/mm
            const double before = t.offset();
            now += msPerEvent;
            t.fingerTravel(-mmPerEvent, now);
            return (before - t.offset()) / mmPerEvent / 7.0;
        };
        // Slow (50 mm/s): no boost.
        QVERIFY(qAbs(run(1, 20) - 1.0) < 1e-6);
        // At the ramp's start (150 mm/s): still none.
        QVERIFY(qAbs(run(1.5, 10) - 1.0) < 1e-6);
        // Halfway up the ramp (375 mm/s): 1.25.
        QVERIFY(qAbs(run(3, 8) - 1.25) < 1e-3);
        // Fast (1000 mm/s and 2000 mm/s): capped at 1.5.
        QVERIFY(qAbs(run(8, 8) - 1.5) < 1e-6);
        QVERIFY(qAbs(run(16, 8) - 1.5) < 1e-6);
    }
    void flickBackCancels()
    {
        SwipeTracker t;
        setup(t);
        QSignalSpy released(&t, &SwipeTracker::released);
        Clock c;
        // Far toward the next post, then a quick flick back: spring back, not commit.
        drag(t, c, repeat(-10, 80), 40, true, false);
        QCOMPARE(t.offset(), -800.0);
        for (int i = 0; i < 5; ++i) {
            c.now += 8;
            t.feed(Update, 15, 0, true, c.now);
        }
        c.now += 8;
        t.feed(End, 0, 0, true, c.now);
        QCOMPARE(released.count(), 1);
        QCOMPARE(released.at(0).at(0).toInt(), 0);
        // A slow drift back that stays far still commits.
        drag(t, c, repeat(-10, 80), 40, true, false);
        for (int i = 0; i < 3; ++i) {
            c.now += 40;
            t.feed(Update, 2, 0, true, c.now);
        }
        c.now += 40;
        t.feed(End, 0, 0, true, c.now);
        QCOMPARE(released.count(), 2);
        QCOMPARE(released.at(1).at(0).toInt(), 1);
    }
    void wheelStepsPerNotch()
    {
        SwipeTracker t;
        QCOMPARE(t.wheelSteps(0, -120, false), 1);
        QCOMPARE(t.wheelSteps(0, 120, false), -1);
        QCOMPARE(t.wheelSteps(0, 120, true), 1);
        QCOMPARE(t.wheelSteps(-120, 0, false), 1);
        QCOMPARE(t.wheelSteps(0, -60, false), 0);
        QCOMPARE(t.wheelSteps(0, -60, false), 1);
        QCOMPARE(t.wheelSteps(0, -240, false), 2);
        QCOMPARE(t.wheelSteps(-10, 120, false), -1);
    }
};

QTEST_GUILESS_MAIN(TstSwipeTracker)
#include "tst_swipetracker.moc"
