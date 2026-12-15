#include "springvalue.h"

#include "reducedmotion.h"

#include <cmath>

using namespace panbooru::core;

SpringValue::SpringValue(QObject *parent)
    : QObject(parent), m_enabled(!panbooru::app::systemReducedMotion())
{
    connect(&m_ticker, &FrameTicker::tick, this, &SpringValue::advance);
}

SpringTuning SpringValue::named() const
{
    switch (m_tuning) {
    case Snappy:
        return springTuning(panbooru::core::Tuning::Snappy);
    case Soft:
        return springTuning(panbooru::core::Tuning::Soft);
    case Scroll:
        return springTuning(panbooru::core::Tuning::Scroll);
    case Flight:
        return springTuning(panbooru::core::Tuning::Flight);
    case Rebound:
        return springTuning(panbooru::core::Tuning::Rebound);
    }
    return {};
}

SpringTuning SpringValue::spring() const
{
    SpringTuning k = named();
    if (m_response > 0)
        k.response = m_response;
    return k;
}

void SpringValue::setTarget(double target)
{
    if (!std::isfinite(target))
        return;
    if (target == m_target && (m_running || m_state.value == target))
        return;
    if (target != m_target) {
        m_target = target;
        emit targetChanged();
    }
    begin();
}

void SpringValue::setTuning(Tuning tuning)
{
    if (tuning == m_tuning)
        return;
    m_tuning = tuning;
    emit tuningChanged();
}

void SpringValue::setResponse(double response)
{
    if (!(response >= 0) || !std::isfinite(response) || response == m_response)
        return;
    m_response = response;
    emit responseChanged();
}

void SpringValue::setEnabled(bool enabled)
{
    if (enabled == m_enabled)
        return;
    m_enabled = enabled;
    emit enabledChanged();
    if (!m_enabled && m_running)
        land();
}

void SpringValue::setEpsilon(double epsilon)
{
    if (!(epsilon > 0) || epsilon == m_epsilon)
        return;
    m_epsilon = epsilon;
    emit epsilonChanged();
}

void SpringValue::start(double velocity)
{
    m_state.velocity = std::isfinite(velocity) ? velocity : 0;
    begin();
}

void SpringValue::stop()
{
    const bool moved = m_state.velocity != 0;
    m_state.velocity = 0;
    setRunning(false);
    if (moved)
        emit valueChanged();
}

void SpringValue::jump(double value)
{
    if (!std::isfinite(value))
        return;
    const bool changed = value != m_state.value || m_state.velocity != 0;
    m_state = {value, 0};
    setRunning(false);
    if (m_target != value) {
        m_target = value;
        emit targetChanged();
    }
    if (changed)
        emit valueChanged();
}

void SpringValue::shift(double delta)
{
    if (!std::isfinite(delta) || delta == 0)
        return;
    m_state.value += delta;
    m_target += delta;
    emit targetChanged();
    emit valueChanged();
}

double SpringValue::noOvershootSpeed(double distance) const
{
    return springNoOvershootSpeed(distance, spring());
}

double SpringValue::landingResponse(double speed) const
{
    return panbooru::core::landingResponse(speed);
}

void SpringValue::advance(double seconds)
{
    if (!m_running || !(seconds > 0))
        return;
    m_state = springStep(m_state, m_target, spring(), seconds);
    if (springSettled(m_state, m_target, m_epsilon, m_epsilon * 20)) {
        land();
        return;
    }
    emit valueChanged();
}

// Starts moving toward the target, or lands at once when there is nowhere to go or motion is off.
void SpringValue::begin()
{
    if (!m_enabled || (m_state.value == m_target && m_state.velocity == 0)) {
        land();
        return;
    }
    setRunning(true);
}

void SpringValue::land()
{
    const bool changed = m_state.value != m_target || m_state.velocity != 0;
    m_state = {m_target, 0};
    // The last value is announced while still running, so `if (running) x = value` sees it.
    if (changed)
        emit valueChanged();
    setRunning(false);
    emit settled();
}

void SpringValue::setRunning(bool running)
{
    if (running)
        m_ticker.start();
    else
        m_ticker.stop();
    if (running == m_running)
        return;
    m_running = running;
    emit runningChanged();
}
