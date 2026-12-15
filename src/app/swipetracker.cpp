#include "swipetracker.h"

#include <algorithm>
#include <cmath>

void SwipeTracker::setWidth(double width)
{
    width = std::max(width, 1.0);
    if (width == m_width)
        return;
    m_width = width;
    emit widthChanged();
}

void SwipeTracker::setCanPrevious(bool can)
{
    if (can == m_canPrevious)
        return;
    m_canPrevious = can;
    emit canPreviousChanged();
    if (m_state == State::Horizontal)
        setOffset(shown(m_rawX));
}

void SwipeTracker::setCanNext(bool can)
{
    if (can == m_canNext)
        return;
    m_canNext = can;
    emit canNextChanged();
    if (m_state == State::Horizontal)
        setOffset(shown(m_rawX));
}

void SwipeTracker::setBusy(bool busy)
{
    if (busy == m_busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void SwipeTracker::setGain(double gain)
{
    gain = std::max(gain, 0.1);
    if (gain == m_gain)
        return;
    m_gain = gain;
    emit gainChanged();
    if (m_state == State::Horizontal)
        setOffset(shown(m_rawX));
}

void SwipeTracker::setState(State state)
{
    const bool was = dragging();
    m_state = state;
    if (was != dragging())
        emit draggingChanged();
}

void SwipeTracker::setOffset(double offset)
{
    if (offset == m_offset)
        return;
    m_offset = offset;
    emit offsetChanged();
}

double SwipeTracker::ease(double x) const
{
    // Linear up to easeFrom * width, then a tanh approach to easeTo * width that never reaches
    // it; the slope stays continuous.
    const double knee = easeFrom * m_width;
    const double rest = (easeTo - easeFrom) * m_width;
    const double a = std::abs(x);
    if (a <= knee)
        return x;
    // Capped so rounding never lets tanh reach 1 (the limit stays out of reach).
    return std::copysign(knee + rest * std::tanh(std::min((a - knee) / rest, 15.0)), x);
}

double SwipeTracker::unease(double o) const
{
    const double knee = easeFrom * m_width;
    const double rest = (easeTo - easeFrom) * m_width;
    const double a = std::min(std::abs(o), knee + rest * (1 - 1e-9));
    if (a <= knee)
        return o;
    return std::copysign(knee + rest * std::atanh((a - knee) / rest), o);
}

double SwipeTracker::shown(double raw) const
{
    // Content moving right (raw > 0) brings in the previous post. `raw` is finger travel.
    const bool open = raw > 0 ? m_canPrevious : m_canNext;
    return open ? ease(raw * m_gain) : raw * m_gain * rubberBand;
}

double SwipeTracker::velocity() const
{
    if (m_samples.size() < 2)
        return 0;
    const Sample &last = m_samples.last();
    // The oldest sample inside the window, or the one just before the last when none is.
    qsizetype from = m_samples.size() - 2;
    for (qsizetype i = 0; i < m_samples.size() - 1; ++i) {
        if (last.time - m_samples.at(i).time <= velocityWindowMs) {
            from = i;
            break;
        }
    }
    const Sample &first = m_samples.at(from);
    const double dt = last.time - first.time;
    return dt > 0 ? (last.offset - first.offset) / dt : 0;
}

void SwipeTracker::release()
{
    const double v = velocity();
    const int direction = m_offset < 0 ? 1 : -1; // step toward the incoming post
    const bool neighbor = direction > 0 ? m_canNext : m_canPrevious;
    const double distance = std::abs(m_offset);
    const bool far = distance >= m_width * commitFraction;
    const bool fast = std::abs(v) >= flickVelocity;
    const bool flick = fast && (v < 0) == (m_offset < 0) && distance >= flickMinOffset;
    // Flicked back toward where it started: the move is called off, however far it got.
    const bool flickBack = fast && (v < 0) != (m_offset < 0);
    const int step = m_offset != 0 && neighbor && !flickBack && (far || flick) ? direction : 0;
    // `released` goes out while `dragging` is still true, so a handler can start what follows
    // (the slide) before bindings on `dragging` see the drag end: no gap between the two.
    emit released(step, v);
    setState(State::Ignored); // momentum of this gesture
    m_samples.clear();
    m_rawX = m_rawY = 0;
    setOffset(0);
}

bool SwipeTracker::feed(int phase, double dx, double dy, bool inverted, double timeMs)
{
    // Content follows the fingers: undo the natural-scrolling inversion.
    if (!inverted) {
        dx = -dx;
        dy = -dy;
    }
    switch (phase) {
    case Qt::ScrollBegin:
        m_samples.clear();
        m_rawX = m_rawY = 0;
        m_fingerGesture = false;
        m_fingerSpeed = 0;
        m_updated = false;
        setOffset(0);
        setState(m_busy ? State::Ignored : State::Undecided);
        if (m_state == State::Undecided)
            m_samples.append({timeMs, 0});
        return true;
    case Qt::ScrollUpdate:
        if (m_state == State::Idle || m_state == State::Ignored)
            return m_state == State::Ignored;
        m_rawY += dy;
        m_updated = true;
        // While the fingers report (macOS), they alone move the post horizontally; if they go
        // quiet mid-gesture (touches cancelled), the scroll deltas take over again.
        applyX(m_fingerGesture && timeMs - m_lastFingerMs < fingerQuietMs ? 0 : dx, timeMs);
        return true;
    case Qt::ScrollEnd:
    case Qt::ScrollMomentum:
        if (m_state == State::Horizontal) {
            m_samples.append({timeMs, m_offset});
            release();
            return true;
        }
        if (m_state == State::Undecided)
            setState(phase == Qt::ScrollEnd ? State::Idle : State::Ignored);
        return m_state != State::Idle || phase == Qt::ScrollEnd;
    default:
        return false;
    }
}

void SwipeTracker::applyX(double dx, double timeMs)
{
    if (m_state == State::Horizontal && dx != 0 && (dx > 0) != (m_offset > 0)
        && std::abs(m_offset) > easeFrom * m_width && (m_offset > 0 ? m_canPrevious : m_canNext)) {
        // Turning back from the eased stretch: move the post at the gain right away (not
        // after unwinding the finger travel the easing swallowed).
        const double o = m_offset + dx * m_gain;
        m_rawX = unease(o) / m_gain;
    } else {
        m_rawX += dx;
    }
    if (m_state == State::Undecided) {
        // Only a gesture that has scrolled (a ScrollUpdate) can lock. On macOS the momentum
        // after a fast swipe begins as a gesture of its own (ScrollBegin, then ScrollMomentum
        // only) while the lifting fingers still report travel: that is no swipe.
        if (!m_updated || std::max(std::abs(m_rawX), std::abs(m_rawY)) < axisLockPx)
            return;
        setState(std::abs(m_rawX) > std::abs(m_rawY) ? State::Horizontal : State::Ignored);
        if (m_state == State::Ignored)
            return;
    }
    setOffset(shown(m_rawX));
    m_samples.append({timeMs, m_offset});
}

void SwipeTracker::fingerTravel(double dxMm, double timeMs)
{
    if (m_state != State::Undecided && m_state != State::Horizontal)
        return;
    // Before the lock, the scroll deltas so far stand for the same motion: start over from the
    // fingers rather than counting it twice.
    if (!m_fingerGesture && m_state == State::Undecided)
        m_rawX = 0;
    // A little speed-adaptive boost: none up to boostFromMmPerS, rising linearly to boostMax at
    // boostToMmPerS and capped there. Speed is smoothed over the last few finger events.
    if (m_fingerGesture && timeMs > m_lastFingerMs) {
        const double speed = std::abs(dxMm) / (timeMs - m_lastFingerMs) * 1000.0;
        m_fingerSpeed += speedSmoothing * (speed - m_fingerSpeed);
    }
    const double ramp = std::clamp((m_fingerSpeed - boostFromMmPerS) / (boostToMmPerS - boostFromMmPerS), 0.0, 1.0);
    const double boost = 1.0 + (boostMax - 1.0) * ramp;
    m_fingerGesture = true;
    m_lastFingerMs = timeMs;
    applyX(dxMm * m_fingerScale * boost, timeMs);
}

void SwipeTracker::setFingerScale(double scale)
{
    scale = std::max(scale, 0.1);
    if (scale == m_fingerScale)
        return;
    m_fingerScale = scale;
    emit fingerScaleChanged();
}

int SwipeTracker::wheelSteps(double angleX, double angleY, bool inverted)
{
    // Physical direction: negative is wheel down / right. Inverted devices report the opposite.
    double delta = std::abs(angleX) > std::abs(angleY) ? angleX : angleY;
    if (inverted)
        delta = -delta;
    m_wheelRemainder += -delta;
    const int steps = static_cast<int>(m_wheelRemainder / notch);
    m_wheelRemainder -= steps * notch;
    return steps;
}

void SwipeTracker::cancel()
{
    if (m_state == State::Idle)
        return;
    m_samples.clear();
    m_rawX = m_rawY = 0;
    setState(State::Ignored);
    setOffset(0);
}
