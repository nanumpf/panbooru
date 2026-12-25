#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

/// The viewer's slideshow clock (docs/features/slideshow.md): decides when to move on, and does
/// nothing else. ViewerSlideshow.qml, one per viewer, tells it what is on screen (`shown`,
/// `failed`, the video's position) and how the next post is doing (`next`), and goes there on
/// `advance`. No I/O.
///
/// A post's time runs only while it is shown. When it is over and the next post is not ready, the
/// current one stays (`progress` stays 1); a post that is not ready after kReadyMs is left out.
/// Posts that can't be shown count until one is: a whole list of them, or kMaxFailures in a row,
/// ends the slideshow (`gaveUp`).
///
/// Three things pause it. `holds`: a bit for each of the viewer's own states that does (side panel,
/// zoom); Play overrides those set. `blocked`: something in front of it or a hidden window; not
/// overridden, and neither is a hidden app (Cmd+H), which it notices itself. `busy`: the viewer
/// moves by itself for a moment (a swipe, the open flight, a removal), so only the time stands
/// still.
class SlideshowController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(int intervalMs MEMBER m_intervalMs WRITE setIntervalMs NOTIFY inputChanged)
    Q_PROPERTY(bool videosToEnd MEMBER m_videosToEnd NOTIFY inputChanged)
    Q_PROPERTY(int longestVideoMs MEMBER m_longestVideoMs NOTIFY inputChanged)
    /// The current post is on screen (a video: it plays).
    Q_PROPERTY(bool shown MEMBER m_shown NOTIFY inputChanged)
    /// The current post can't be shown.
    Q_PROPERTY(bool failed MEMBER m_failed NOTIFY inputChanged)
    Q_PROPERTY(bool video MEMBER m_video NOTIFY inputChanged)
    Q_PROPERTY(qint64 position MEMBER m_position NOTIFY inputChanged)
    Q_PROPERTY(qint64 duration MEMBER m_duration NOTIFY inputChanged)
    /// Animated post: how far its first loop is, 1 once it is through (and for every other post).
    Q_PROPERTY(double loopProgress MEMBER m_loopProgress NOTIFY inputChanged)
    Q_PROPERTY(Next next MEMBER m_next NOTIFY inputChanged)
    /// Posts in the list.
    Q_PROPERTY(int count MEMBER m_count NOTIFY inputChanged)
    Q_PROPERTY(int holds MEMBER m_holds WRITE setHolds NOTIFY inputChanged)
    Q_PROPERTY(bool blocked MEMBER m_blocked WRITE setBlocked NOTIFY inputChanged)
    Q_PROPERTY(bool busy MEMBER m_busy WRITE setBusy NOTIFY inputChanged)

    /// Started and not stopped, also while paused and at the end.
    Q_PROPERTY(bool active READ active NOTIFY stateChanged)
    /// Paused by the user.
    Q_PROPERTY(bool paused READ paused NOTIFY stateChanged)
    /// The last post's time is over and nothing follows.
    Q_PROPERTY(bool ended READ ended NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    /// Paused, by the user or anything else.
    Q_PROPERTY(bool standing READ standing NOTIFY stateChanged)
    /// The display is kept on.
    Q_PROPERTY(bool awake READ running NOTIFY runningChanged)
    /// The share of the current post's time that is over, 0 to 1.
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)

public:
    enum Next {
        NoNext, ///< the list ends with the current post
        NextLoading,
        NextReady,
        NextFailed,
        NextComing, ///< the list ends here for now: more posts are on their way
    };
    Q_ENUM(Next)

    static constexpr int kTickMs = 33;
    static constexpr int kReadyMs = 10'000; ///< for a post to be ready
    static constexpr int kFailedMs = 1'000; ///< between next posts that fail, so a short
                                            ///< outage does not use up kMaxFailures
    static constexpr int kMaxFailures = 30;
    static constexpr int kSkipAhead = 5;   ///< next posts passed over before the current one is due
    static constexpr int kLoopMs = 30'000; ///< longest loop waited for
    static constexpr int kAskMoreMs = 2'000; ///< until it asks again, then twice as long each time
    static constexpr int kMorePostsMs = 120'000;

    explicit SlideshowController(QObject *parent = nullptr);
    ~SlideshowController() override;

    bool active() const { return m_active; }
    bool paused() const { return m_paused; }
    bool ended() const { return m_ended; }
    bool running() const { return m_active && !m_ended && !standing(); }
    bool standing() const;
    double progress() const { return m_progress; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    /// Pause, or play on, also over a hold.
    Q_INVOKABLE void togglePause();
    /// Another post is on screen (or the same one again): its time starts over.
    Q_INVOKABLE void restart();
    Q_INVOKABLE void videoEnded();

    void setIntervalMs(int ms);
    void setHolds(int holds);
    void setBlocked(bool blocked);
    void setBusy(bool busy);

    /// Told when the display must stay on and when it may sleep again. The default is a
    /// DisplayWake.
    void setDisplayWake(std::function<void(bool)> wake);
    /// Tests: time passes only through `advanceBy`.
    void setManualClock(bool manual);
    void advanceBy(int ms);

Q_SIGNALS:
    void inputChanged();
    void stateChanged();
    void runningChanged();
    void progressChanged();
    void advance();    ///< to the next post
    void skipNext();   ///< name another next post
    void moreWanted(); ///< the next page
    /// Stopped: no post could be shown, or (`noMorePosts`) more posts did not come.
    void gaveUp(bool noMorePosts);

private:
    void update();
    void tick(int ms);
    void timeCurrent(int ms);
    void followNext(int ms);
    /// False when that was one too many: it has stopped.
    bool countFailure();
    int failuresLeft() const;
    void giveUp(bool noMorePosts);
    void resetPost();
    void setProgress(double progress);

    int m_intervalMs = 5000;
    bool m_videosToEnd = true;
    int m_longestVideoMs = 120'000;
    bool m_shown = false;
    bool m_failed = false;
    bool m_video = false;
    qint64 m_position = 0;
    qint64 m_duration = 0;
    double m_loopProgress = 1;
    Next m_next = NoNext;
    int m_count = 0;
    int m_holds = 0;
    bool m_blocked = false;
    bool m_appHidden = false;
    bool m_busy = false;

    bool m_active = false;
    bool m_paused = false;
    bool m_ended = false;
    int m_overridden = 0; ///< the holds that Play has overridden
    double m_progress = 0;

    // The current post.
    int m_elapsed = 0;  ///< shown for
    int m_waited = 0;   ///< not shown for
    qint64 m_from = -1; ///< where its video was when it was first shown
    bool m_wasShown = false;
    bool m_videoEnded = false;
    bool m_due = false; ///< its time is over
    // The next one.
    int m_skipped = 0;
    int m_nextWaited = 0;
    int m_moreWaited = 0;
    int m_askAt = 0;
    int m_failures = 0; ///< posts in a row that could not be shown

    bool m_manual = false;
    bool m_awake = false;
    std::function<void(bool)> m_wake;
    std::shared_ptr<void> m_hiddenWatch;
    QTimer m_timer;
    QElapsedTimer m_clock;
};
