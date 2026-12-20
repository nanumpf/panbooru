#include "swipenavigation.h"

#include <QWheelEvent>

#include <algorithm>
#include <cmath>

void SwipeNavigation::setWindow(QQuickWindow *window)
{
    if (m_window == window)
        return;
    cancel();
    if (m_window)
        m_window->removeEventFilter(this);
    m_window = window;
    if (m_window)
        m_window->installEventFilter(this);
    emit windowChanged();
}

void SwipeNavigation::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (!enabled)
        cancel();
    emit enabledChanged();
}

void SwipeNavigation::setCanGoBack(bool can)
{
    if (m_canGoBack == can)
        return;
    m_canGoBack = can;
    emit canGoBackChanged();
}

void SwipeNavigation::setCanGoForward(bool can)
{
    if (m_canGoForward == can)
        return;
    m_canGoForward = can;
    emit canGoForwardChanged();
}

void SwipeNavigation::setSwipe(int direction, double progress)
{
    if (m_direction == direction && m_progress == progress)
        return;
    m_direction = direction;
    m_progress = progress;
    emit swipeChanged();
}

void SwipeNavigation::cancel()
{
    // The rest of a cancelled swipe is not scrolling either.
    if (m_state == State::Swiping)
        m_swallowRest = true;
    m_state = State::Idle;
    setSwipe(0, 0);
}

bool SwipeNavigation::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window) {
        if (event->type() == QEvent::Wheel)
            return wheel(static_cast<QWheelEvent *>(event)) || QObject::eventFilter(watched, event);
        // The end of the gesture may never arrive.
        if (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide)
            cancel();
    }
    return QObject::eventFilter(watched, event);
}

bool SwipeNavigation::wheel(const QWheelEvent *event)
{
    switch (event->phase()) {
    case Qt::ScrollBegin:
        // Not yet the end of `m_swallowRest`: on macOS the momentum after a fast swipe can begin
        // as a gesture of its own (ScrollBegin, then ScrollMomentum only).
        cancel();
        m_travel = {};
        if (m_enabled && event->modifiers() == Qt::NoModifier)
            m_state = State::Undecided;
        else
            m_swallowRest = false;
        return false;
    case Qt::ScrollUpdate: {
        if (m_state == State::Idle)
            return m_swallowRest;
        m_swallowRest = false;
        // Finger direction: undo the natural-scrolling inversion.
        const QPointF delta = event->pixelDelta();
        m_travel += event->inverted() ? delta : -delta;
        const double x = std::abs(m_travel.x());
        const double y = std::abs(m_travel.y());
        if (m_state == State::Undecided) {
            if (std::max(x, y) < lockPx)
                return false;
            const bool goesBack = m_travel.x() > 0;
            if (x < lockRatio * y || !(goesBack ? m_canGoBack : m_canGoForward)) {
                m_state = State::Idle;
                return false;
            }
            m_state = State::Swiping;
            m_direction = goesBack ? -1 : 1;
        }
        setSwipe(m_direction, std::clamp(-m_direction * m_travel.x() / commitPx, 0.0, 1.0));
        return true;
    }
    case Qt::ScrollEnd:
    case Qt::ScrollMomentum: {
        if (m_state != State::Swiping) {
            m_state = State::Idle;
            return m_swallowRest;
        }
        const int direction = m_progress >= 1 ? m_direction : 0;
        cancel();
        if (direction < 0 && m_canGoBack)
            emit back();
        else if (direction > 0 && m_canGoForward)
            emit forward();
        return true;
    }
    default:
        return false;
    }
}
