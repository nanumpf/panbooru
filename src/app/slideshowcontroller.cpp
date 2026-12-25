#include "slideshowcontroller.h"

#include "apphidden.h"
#include "displaywake.h"

#include <QDebug>

#include <algorithm>
#include <memory>

SlideshowController::SlideshowController(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(kTickMs);
    m_timer.setTimerType(Qt::PreciseTimer);
    // A stall (the machine slept) is no time the post was looked at.
    connect(&m_timer, &QTimer::timeout, this,
            [this] { tick(int(std::min<qint64>(m_clock.restart(), 250))); });
    m_wake = [wake = std::make_shared<panbooru::app::DisplayWake>()](bool on) { wake->set(on); };
    m_hiddenWatch = panbooru::app::watchAppHidden([this](bool hidden) {
        m_appHidden = hidden;
        update();
    });
}

SlideshowController::~SlideshowController()
{
    if (m_awake && m_wake)
        m_wake(false);
}

bool SlideshowController::standing() const
{
    return m_active && !m_ended &&
           (m_paused || m_blocked || m_appHidden || (m_holds & ~m_overridden));
}

void SlideshowController::start()
{
    if (m_active)
        return;
    m_active = true;
    m_paused = false;
    m_overridden = m_holds;
    m_failures = 0;
    resetPost();
    update();
}

void SlideshowController::stop()
{
    if (!m_active)
        return;
    m_active = false;
    m_paused = false;
    resetPost();
    update();
}

void SlideshowController::togglePause()
{
    if (!m_active || m_ended)
        return;
    // Blocked, nothing can be said about the rest: this is about the user's own pause.
    if (m_paused || (m_holds & ~m_overridden)) {
        m_paused = false;
        m_overridden = m_holds;
    } else if (!m_blocked && !m_appHidden) {
        m_paused = true;
    }
    update();
}

void SlideshowController::restart()
{
    if (!m_active)
        return;
    resetPost();
    update();
}

void SlideshowController::videoEnded()
{
    if (m_active)
        m_videoEnded = true;
}

void SlideshowController::setIntervalMs(int ms)
{
    ms = std::max(1, ms);
    if (ms == m_intervalMs)
        return;
    m_intervalMs = ms;
    if (!m_due)
        m_elapsed = 0;
    Q_EMIT inputChanged();
}

void SlideshowController::setHolds(int holds)
{
    if (holds == m_holds)
        return;
    m_holds = holds;
    m_overridden &= holds;
    Q_EMIT inputChanged();
    update();
}

void SlideshowController::setBlocked(bool blocked)
{
    if (blocked == m_blocked)
        return;
    m_blocked = blocked;
    Q_EMIT inputChanged();
    update();
}

void SlideshowController::setBusy(bool busy)
{
    if (busy == m_busy)
        return;
    m_busy = busy;
    Q_EMIT inputChanged();
    update();
}

void SlideshowController::setDisplayWake(std::function<void(bool)> wake)
{
    m_wake = std::move(wake);
}

void SlideshowController::setManualClock(bool manual)
{
    m_manual = manual;
    update();
}

void SlideshowController::advanceBy(int ms)
{
    constexpr int step = 50;
    for (; ms > 0; ms -= step)
        tick(std::min(ms, step));
}

/// Brings the timer and the display in line with the state, and tells it.
void SlideshowController::update()
{
    const bool ticking = running() && !m_busy && !m_manual;
    if (ticking && !m_timer.isActive()) {
        m_clock.start();
        m_timer.start();
    } else if (!ticking) {
        m_timer.stop();
    }
    const bool changed = m_awake != running();
    if (changed) {
        m_awake = running();
        if (m_wake)
            m_wake(m_awake);
    }
    Q_EMIT stateChanged();
    if (changed)
        Q_EMIT runningChanged();
}

void SlideshowController::tick(int ms)
{
    if (!running() || m_busy)
        return;
    timeCurrent(ms);
    if (m_active)
        followNext(ms);
    // Whatever that signalled may have changed everything: nothing goes after it.
}

/// Lets the current post's time pass; `m_due` when it is over.
void SlideshowController::timeCurrent(int ms)
{
    if (m_due)
        return;
    if (m_video && m_videoEnded && m_videosToEnd) {
        m_due = true;
    } else if (m_failed) {
        m_elapsed += ms;
        setProgress(double(m_elapsed) / m_intervalMs);
        m_due = m_elapsed >= m_intervalMs;
        if (m_due && !countFailure())
            return;
    } else if (!m_shown) {
        m_waited += ms;
        m_due = m_waited >= kReadyMs;
        if (m_due && !countFailure())
            return;
    } else {
        m_waited = 0;
        if (!m_wasShown) {
            m_wasShown = true;
            m_failures = 0;
            m_from = m_position;
        }
        if (m_video && m_videosToEnd) {
            const qint64 cap = m_from + m_longestVideoMs;
            const qint64 end = m_duration > 0 ? std::min(m_duration, cap) : cap;
            setProgress(double(m_position - m_from) / double(std::max<qint64>(1, end - m_from)));
            m_due = m_position >= cap;
        } else {
            m_elapsed += ms;
            setProgress(double(m_elapsed) / m_intervalMs);
            // By what is through so far; nothing yet: not told before kLoopMs.
            const bool looped = m_loopProgress >= 1 ||
                                m_elapsed >= (m_loopProgress > 0 ? m_loopProgress : 1) * kLoopMs;
            m_due = m_elapsed >= m_intervalMs && looped;
        }
    }
    if (m_due)
        setProgress(1);
}

void SlideshowController::followNext(int ms)
{
    switch (m_next) {
    case NextReady:
        if (m_due)
            Q_EMIT advance();
        return;
    case NextLoading:
    case NextFailed:
        // Failed ones are passed over ahead of time, so the one after is ready when it is due.
        // Not many, and never the one that ends the slideshow: they may be there again by then.
        if (!m_due && (m_next == NextLoading || m_skipped >= kSkipAhead || failuresLeft() <= 1))
            return;
        m_nextWaited += ms;
        if (m_nextWaited < (m_next == NextFailed ? kFailedMs : kReadyMs))
            return;
        m_nextWaited = 0;
        ++m_skipped;
        if (countFailure())
            Q_EMIT skipNext();
        return;
    case NextComing: {
        if (!m_due)
            return;
        const bool ask = m_moreWaited >= m_askAt;
        if (ask)
            m_askAt = 2 * m_askAt + kAskMoreMs;
        m_moreWaited += ms;
        if (m_moreWaited >= kMorePostsMs)
            giveUp(true);
        else if (ask)
            Q_EMIT moreWanted();
        return;
    }
    case NoNext:
        if (!m_due)
            return;
        m_ended = true;
        update();
        return;
    }
}

/// Until it gives up.
int SlideshowController::failuresLeft() const
{
    return std::clamp(m_count, 1, kMaxFailures) - m_failures;
}

bool SlideshowController::countFailure()
{
    ++m_failures;
    qDebug("Slideshow: left out a post that could not be shown (%d in a row)", m_failures);
    if (failuresLeft() > 0)
        return true;
    giveUp(false);
    return false;
}

void SlideshowController::giveUp(bool noMorePosts)
{
    stop();
    Q_EMIT gaveUp(noMorePosts);
}

void SlideshowController::resetPost()
{
    m_ended = false;
    m_elapsed = 0;
    m_waited = 0;
    m_from = -1;
    m_wasShown = false;
    m_videoEnded = false;
    m_due = false;
    m_nextWaited = 0;
    m_skipped = 0;
    m_moreWaited = 0;
    m_askAt = 0;
    setProgress(0);
}

void SlideshowController::setProgress(double progress)
{
    progress = std::clamp(progress, 0.0, 1.0);
    if (progress == m_progress)
        return;
    m_progress = progress;
    Q_EMIT progressChanged();
}
