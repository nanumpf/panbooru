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

double SwipeTracker::shown(double raw) const
{
    // Content moving right (raw > 0) brings in the previous post. `raw` is finger travel.
    const bool open = raw > 0 ? m_canPrevious : m_canNext;
    return raw * m_gain * (open ? 1 : rubberBand);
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
    const bool flick = std::abs(v) >= flickVelocity && (v < 0) == (m_offset < 0)
                       && distance >= flickMinOffset;
    const int step = m_offset != 0 && neighbor && (far || flick) ? direction : 0;
    setState(State::Ignored); // momentum of this gesture
    emit released(step, v);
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
        setOffset(0);
        setState(m_busy ? State::Ignored : State::Undecided);
        if (m_state == State::Undecided)
            m_samples.append({timeMs, 0});
        return true;
    case Qt::ScrollUpdate:
        if (m_state == State::Idle || m_state == State::Ignored)
            return m_state == State::Ignored;
        m_rawX += dx;
        m_rawY += dy;
        if (m_state == State::Undecided) {
            if (std::max(std::abs(m_rawX), std::abs(m_rawY)) < axisLockPx)
                return true;
            setState(std::abs(m_rawX) > std::abs(m_rawY) ? State::Horizontal : State::Ignored);
            if (m_state == State::Ignored)
                return true;
        }
        // The post moves at most one width: the neighbor stops where it lands. Clamping the
        // finger travel (not the offset) makes a reversal follow the fingers at once.
        m_rawX = std::clamp(m_rawX, -m_width / m_gain, m_width / m_gain);
        setOffset(shown(m_rawX));
        m_samples.append({timeMs, m_offset});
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
