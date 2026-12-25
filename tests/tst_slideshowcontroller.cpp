// The slideshow's clockwork (docs/features/slideshow.md), on a clock the test moves by hand.

#include "slideshowcontroller.h"

#include <QSignalSpy>
#include <QtTest>

#include <memory>

#ifdef Q_OS_MACOS
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace
{
/// A slideshow whose post is on screen and whose next post is ready.
struct Show {
    QList<bool> wake; // outlives the controller, which reports to it to the last
    SlideshowController c;
    QSignalSpy advance{&c, &SlideshowController::advance};
    QSignalSpy skip{&c, &SlideshowController::skipNext};
    QSignalSpy more{&c, &SlideshowController::moreWanted};
    QSignalSpy gaveUp{&c, &SlideshowController::gaveUp};

    Show()
    {
        c.setManualClock(true);
        c.setDisplayWake([this](bool on) { wake.append(on); });
        c.setProperty("intervalMs", 5000);
        c.setProperty("longestVideoMs", 120000);
        c.setProperty("count", 100);
        c.setProperty("shown", true);
        c.setProperty("next", SlideshowController::NextReady);
        // The viewer goes to the next post.
        QObject::connect(&c, &SlideshowController::advance, &c, &SlideshowController::restart);
        c.start();
    }
    double progress() const { return c.property("progress").toDouble(); }
    bool is(const char *name) const { return c.property(name).toBool(); }
    void set(const char *name, const QVariant &value) { QVERIFY(c.setProperty(name, value)); }
};
} // namespace

class TstSlideshowController : public QObject
{
    Q_OBJECT
private slots:
    void advancesEveryInterval()
    {
        Show s;
        s.c.advanceBy(4900);
        QCOMPARE(s.advance.count(), 0);
        QVERIFY(qAbs(s.progress() - 0.98) < 0.001);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 1);
        QCOMPARE(s.progress(), 0.0);
        s.c.advanceBy(10000);
        QCOMPARE(s.advance.count(), 3);
    }

    void intervalStartsOnceShown()
    {
        Show s;
        s.set("shown", false);
        s.c.advanceBy(8000);
        QCOMPARE(s.progress(), 0.0);
        s.set("shown", true);
        s.c.advanceBy(4900);
        QCOMPARE(s.advance.count(), 0);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 1);
    }

    void waitsForTheNextPost()
    {
        Show s;
        s.set("next", SlideshowController::NextLoading);
        s.c.advanceBy(9000); // 4 s past its time
        QCOMPARE(s.advance.count(), 0);
        QCOMPARE(s.progress(), 1.0); // full, and it stays so
        s.set("next", SlideshowController::NextReady);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 1);
        QCOMPARE(s.skip.count(), 0);
    }

    void skipsANextPostNotReadyAfterTenSeconds()
    {
        Show s;
        s.set("next", SlideshowController::NextLoading);
        s.c.advanceBy(14900);
        QCOMPARE(s.skip.count(), 0);
        s.c.advanceBy(100);
        QCOMPARE(s.skip.count(), 1);
        // The one after it gets its own ten seconds.
        s.c.advanceBy(9900);
        QCOMPARE(s.skip.count(), 1);
        s.c.advanceBy(100);
        QCOMPARE(s.skip.count(), 2);
        QCOMPARE(s.advance.count(), 0);
    }

    void passesOverAFailedNextPostAheadOfTime()
    {
        Show s;
        s.set("next", SlideshowController::NextFailed);
        s.c.advanceBy(950);
        QCOMPARE(s.skip.count(), 0);
        s.c.advanceBy(50);
        QCOMPARE(s.skip.count(), 1);
        s.set("next", SlideshowController::NextReady);
        s.c.advanceBy(4000);
        QCOMPARE(s.advance.count(), 1); // still on time
    }

    void leavesAPostThatNeverShows()
    {
        Show s;
        s.set("shown", false);
        s.c.advanceBy(9900);
        QCOMPARE(s.advance.count(), 0);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 1);
    }

    void leavesAFailedPostAfterTheInterval()
    {
        Show s;
        s.set("shown", false);
        s.set("failed", true);
        s.c.advanceBy(4900);
        QCOMPARE(s.advance.count(), 0);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 1);
    }

    // A video that stops moving for good is left like one that never showed.
    void leavesAPostThatStandsStill()
    {
        Show s;
        s.set("video", true);
        s.set("duration", 60000);
        s.set("position", 20000);
        s.c.advanceBy(1000);
        s.set("shown", false);
        s.c.advanceBy(10000);
        QCOMPARE(s.advance.count(), 1);
    }

    void givesUpWhenEveryPostFails()
    {
        Show s;
        s.set("count", 4);
        s.set("shown", false);
        s.set("failed", true);
        s.c.advanceBy(3 * 5000);
        QCOMPARE(s.advance.count(), 3);
        QVERIFY(s.is("active"));
        s.c.advanceBy(100000);
        QCOMPARE(s.advance.count(), 3);
        QCOMPARE(s.gaveUp.count(), 1);
        QCOMPARE(s.gaveUp.first().first().toBool(), false);
        QVERIFY(!s.is("active"));
        QCOMPARE(s.wake.last(), false);
    }

    void givesUpAfterThirtyFailuresInALongList()
    {
        Show s;
        s.set("count", 5000);
        s.set("next", SlideshowController::NextFailed);
        s.c.advanceBy(29900);
        QCOMPARE(s.skip.count(), 29);
        s.c.advanceBy(100000);
        QCOMPARE(s.skip.count(), 29);
        QCOMPARE(s.gaveUp.count(), 1);
    }

    // Ahead of time only a few are passed over, and the slideshow never ends before the post on
    // screen has had its time.
    void passesOverOnlyAFewAheadOfTime()
    {
        Show s;
        s.set("intervalMs", 60000);
        s.set("next", SlideshowController::NextFailed);
        s.c.advanceBy(59000);
        QCOMPARE(s.skip.count(), 5);
        QCOMPARE(s.gaveUp.count(), 0);
        s.c.advanceBy(3000); // due: it goes on
        QVERIFY(s.skip.count() > 5);

        Show few;
        few.set("intervalMs", 60000);
        few.set("count", 3);
        few.set("next", SlideshowController::NextFailed);
        few.c.advanceBy(59000);
        QCOMPARE(few.gaveUp.count(), 0);
        few.c.advanceBy(3000);
        QCOMPARE(few.gaveUp.count(), 1);
    }

    void aShownPostClearsTheFailures()
    {
        Show s;
        s.set("count", 3);
        for (int i = 0; i < 4; ++i) {
            s.set("next", SlideshowController::NextFailed);
            s.c.advanceBy(2000); // two of three
            s.set("next", SlideshowController::NextReady);
            s.c.advanceBy(3000);
            QCOMPARE(s.advance.count(), i + 1);
        }
        QCOMPARE(s.gaveUp.count(), 0);
    }

    void videoPlaysToItsEnd()
    {
        Show s;
        s.set("video", true);
        s.set("duration", 60000);
        s.set("position", 0);
        s.c.advanceBy(100);
        s.set("position", 30000);
        s.c.advanceBy(20000);
        QCOMPARE(s.advance.count(), 0);
        QVERIFY(qAbs(s.progress() - 0.5) < 0.001);
        s.c.videoEnded();
        s.set("shown", false); // it stands at its end
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 1);
    }

    void longVideoLeavesAtTheCap()
    {
        Show s;
        s.set("video", true);
        s.set("duration", 600000);
        s.set("position", 0);
        s.c.advanceBy(50);
        s.set("position", 60000);
        s.c.advanceBy(50);
        QVERIFY(qAbs(s.progress() - 0.5) < 0.001);
        s.set("position", 120000);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 1);
    }

    void capCountsFromWhereTheVideoWasStarted()
    {
        Show s;
        s.set("video", true);
        s.set("duration", 600000);
        s.set("position", 300000);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 0);
        s.set("position", 419000);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 0);
        s.set("position", 420000);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 1);
    }

    void videoForOneInterval()
    {
        Show s;
        s.set("videosToEnd", false);
        s.set("video", true);
        s.set("duration", 60000);
        s.c.advanceBy(5000);
        QCOMPARE(s.advance.count(), 1);
    }

    void animationPlaysOneLoop()
    {
        Show s;
        s.set("loopProgress", 0.5);
        s.c.advanceBy(6000); // a loop of 12 s by the look of it
        QCOMPARE(s.advance.count(), 0);
        s.set("loopProgress", 1.0);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 1);
        // A loop of more than 30 s is not waited for.
        s.set("loopProgress", 0.1);
        s.c.advanceBy(5000);
        QCOMPARE(s.advance.count(), 2);
        // Nor one that got slower on the way: half of it took 15 s.
        s.set("loopProgress", 0.5);
        s.c.advanceBy(14900);
        QCOMPARE(s.advance.count(), 2);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 3);
        // Still on its first frame: nothing says yet how long it takes.
        s.set("loopProgress", 0.0);
        s.c.advanceBy(29900);
        QCOMPARE(s.advance.count(), 3);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 4);
    }

    void pauseKeepsTheTimeLeft()
    {
        Show s;
        s.c.advanceBy(3000);
        s.c.togglePause();
        QVERIFY(s.is("paused") && s.is("standing") && !s.is("running"));
        s.c.advanceBy(60000);
        QCOMPARE(s.advance.count(), 0);
        QVERIFY(qAbs(s.progress() - 0.6) < 0.001);
        s.c.togglePause();
        s.c.advanceBy(2000);
        QCOMPARE(s.advance.count(), 1);
    }

    void holdsPauseUntilTheyGo()
    {
        Show s;
        s.set("holds", 1);
        QVERIFY(!s.is("running"));
        s.c.advanceBy(60000);
        QCOMPARE(s.advance.count(), 0);
        s.set("holds", 0);
        QVERIFY(s.is("running"));
        s.c.advanceBy(5000);
        QCOMPARE(s.advance.count(), 1);
    }

    void playOverridesAHold()
    {
        Show s;
        s.set("holds", 1); // a bit for each thing that holds
        s.c.togglePause(); // it stands, so this is Play
        QVERIFY(s.is("running") && !s.is("paused"));
        s.set("holds", 3); // something else begins
        QVERIFY(!s.is("running"));
        s.set("holds", 1);
        QVERIFY(s.is("running"));
        s.set("holds", 3);
        s.set("holds", 2); // the one overridden goes, the other is still there
        QVERIFY(!s.is("running"));
        s.set("holds", 0);
        QVERIFY(s.is("running"));
        s.set("holds", 1); // and the next one pauses again
        QVERIFY(!s.is("running"));
    }

    void startingOverridesAHold()
    {
        SlideshowController c;
        c.setManualClock(true);
        c.setDisplayWake({});
        c.setProperty("holds", 1);
        c.start();
        QVERIFY(c.property("running").toBool());
    }

    void blockedCannotBeOverridden()
    {
        Show s;
        s.set("blocked", true);
        s.c.togglePause();
        QVERIFY(!s.is("running"));
        s.set("blocked", false);
        QVERIFY(s.is("running"));
    }

    // A pause of the user's outlasts whatever else paused it.
    void userPauseSurvivesAPopover()
    {
        Show s;
        s.c.togglePause();
        s.set("blocked", true);
        s.set("holds", 1);
        s.set("blocked", false);
        s.set("holds", 0);
        QVERIFY(!s.is("running"));
    }

    void busyOnlyStopsTheTime()
    {
        Show s;
        s.set("busy", true);
        s.c.advanceBy(60000);
        QCOMPARE(s.advance.count(), 0);
        QVERIFY(s.is("running") && s.is("awake"));
        s.set("busy", false);
        s.c.advanceBy(5000);
        QCOMPARE(s.advance.count(), 1);
    }

    void displayStaysOnOnlyWhileItRuns()
    {
        Show s;
        QCOMPARE(s.wake, QList<bool>{true});
        s.c.togglePause();
        QCOMPARE(s.wake.last(), false);
        s.c.togglePause();
        QCOMPARE(s.wake.last(), true);
        s.set("blocked", true); // minimized
        QCOMPARE(s.wake.last(), false);
        s.set("blocked", false);
        s.c.advanceBy(20000);
        QCOMPARE(s.wake.last(), true);
        s.c.stop();
        QCOMPARE(s.wake, QList<bool>({true, false, true, false, true, false}));
    }

    // Every post starts the state over; that is no news about running.
    void runningChangesOnlyWhenItDoes()
    {
        Show s;
        QSignalSpy running(&s.c, SIGNAL(runningChanged()));
        QVERIFY(running.isValid());
        s.c.advanceBy(20000);
        QCOMPARE(s.advance.count(), 4);
        QCOMPARE(running.count(), 0);
        s.c.togglePause();
        s.c.togglePause();
        s.c.stop();
        QCOMPARE(running.count(), 3);
    }

#ifdef Q_OS_MACOS
    // Cmd+H leaves the window's own state alone.
    void hiddenAppPauses()
    {
        Show s;
        const auto post = [](CFStringRef name) {
            CFNotificationCenterPostNotification(CFNotificationCenterGetLocalCenter(), name, nullptr,
                                                 nullptr, true);
        };
        post(CFSTR("NSApplicationDidHideNotification"));
        QVERIFY(!s.is("running") && s.is("active"));
        QCOMPARE(s.wake.last(), false);
        post(CFSTR("NSApplicationDidUnhideNotification"));
        QVERIFY(s.is("running"));
    }
#endif

    void displayIsReleasedWithTheViewer()
    {
        QList<bool> wake;
        {
            SlideshowController c;
            c.setManualClock(true);
            c.setDisplayWake([&](bool on) { wake.append(on); });
            c.start();
        }
        QCOMPARE(wake, QList<bool>({true, false}));
    }

    void waitsForMorePosts()
    {
        Show s;
        s.set("next", SlideshowController::NextComing);
        s.c.advanceBy(4900);
        QCOMPARE(s.more.count(), 0);
        s.c.advanceBy(100);
        QCOMPARE(s.more.count(), 1); // at once, then after 2 s, 4 s, 8 s...
        s.c.advanceBy(13900);
        QCOMPARE(s.more.count(), 3);
        s.c.advanceBy(1000);
        QCOMPARE(s.more.count(), 4);
        QCOMPARE(s.advance.count(), 0);
        s.set("next", SlideshowController::NextReady);
        s.c.advanceBy(50);
        QCOMPARE(s.advance.count(), 1);
    }

    void givesUpOnMorePosts()
    {
        Show s;
        s.set("next", SlideshowController::NextComing);
        s.c.advanceBy(5000 + 119000);
        QCOMPARE(s.gaveUp.count(), 0);
        s.c.advanceBy(1100);
        QCOMPARE(s.gaveUp.count(), 1);
        QCOMPARE(s.gaveUp.first().first().toBool(), true);
        QVERIFY(!s.is("active"));
    }

    void endsOnTheLastPost()
    {
        Show s;
        s.set("next", SlideshowController::NoNext);
        s.c.advanceBy(4900);
        QVERIFY(!s.is("ended"));
        s.c.advanceBy(100);
        QVERIFY(s.is("ended") && s.is("active") && !s.is("running") && !s.is("standing"));
        QCOMPARE(s.wake.last(), false);
        s.c.advanceBy(60000);
        QCOMPARE(s.advance.count(), 0);
        // A step back goes on.
        s.set("next", SlideshowController::NextReady);
        s.c.restart();
        QVERIFY(!s.is("ended") && s.is("running"));
        s.c.advanceBy(5000);
        QCOMPARE(s.advance.count(), 1);
    }

    void anotherPostStartsTheIntervalOver()
    {
        Show s;
        s.c.advanceBy(4000);
        s.c.restart();
        QCOMPARE(s.progress(), 0.0);
        s.c.advanceBy(4900);
        QCOMPARE(s.advance.count(), 0);
        s.c.togglePause();
        s.c.restart(); // a step while paused stays paused
        QVERIFY(s.is("paused"));
    }

    void anotherIntervalStartsOver()
    {
        Show s;
        s.set("intervalMs", 60000);
        s.c.advanceBy(30000);
        s.set("intervalMs", 3000);
        s.c.advanceBy(2900);
        QCOMPARE(s.advance.count(), 0);
        s.c.advanceBy(100);
        QCOMPARE(s.advance.count(), 1);
    }

    void nothingMovesAfterStop()
    {
        Show s;
        s.c.advanceBy(4900);
        s.c.stop();
        QVERIFY(!s.is("active") && !s.is("running") && !s.is("standing"));
        QCOMPARE(s.progress(), 0.0);
        s.c.videoEnded();
        s.c.restart();
        s.c.togglePause();
        s.c.advanceBy(60000);
        QCOMPARE(s.advance.count() + s.skip.count() + s.gaveUp.count(), 0);
        s.c.start();
        QVERIFY(s.is("running") && !s.is("paused"));
    }

    // Stopped by what `advance` led to (the viewer closed): the same call must not go on.
    void stoppedWhileAdvancing()
    {
        Show s;
        connect(&s.c, &SlideshowController::advance, &s.c, &SlideshowController::stop);
        s.c.advanceBy(60000);
        QCOMPARE(s.advance.count(), 1);
        QVERIFY(!s.is("active"));
    }

    // The one check with the real timer: it runs, and stops.
    void realClockTicks()
    {
        SlideshowController c;
        c.setDisplayWake({});
        c.setProperty("intervalMs", 60);
        c.setProperty("shown", true);
        c.setProperty("next", SlideshowController::NextReady);
        QSignalSpy advance(&c, &SlideshowController::advance);
        c.start();
        QTRY_VERIFY(advance.count() > 0);
        c.stop();
        const auto count = advance.count();
        QTest::qWait(150);
        QCOMPARE(advance.count(), count);
    }
};

QTEST_MAIN(TstSlideshowController)
#include "tst_slideshowcontroller.moc"
