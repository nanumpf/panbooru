#include "zoomcontroller.h"

#include "reducedmotion.h"

#include <algorithm>
#include <cmath>

using namespace panbooru::core;

namespace
{

// The pan shown for a pointer pan `raw`: itself inside the limit, rubber-banded beyond it.
double banded(double raw, double limit, double dimension)
{
    if (std::abs(raw) <= limit)
        return raw;
    const double beyond = rubberBand(std::abs(raw) - limit, dimension);
    return raw < 0 ? -(limit + beyond) : limit + beyond;
}

// The pointer pan that shows as `shown` (inverse of `banded`).
double unbanded(double shown, double limit, double dimension)
{
    if (std::abs(shown) <= limit || !(dimension > 0))
        return shown;
    const double beyond = std::min(std::abs(shown) - limit, dimension * 0.999);
    const double distance = dimension / rubberBandFactor * (1 / (1 - beyond / dimension) - 1);
    return shown < 0 ? -(limit + distance) : limit + distance;
}

} // namespace

ZoomController::ZoomController(QObject *parent)
    : QObject(parent), m_motionEnabled(!panbooru::app::systemReducedMotion())
{
    m_zoom = initialZoom(m_image, m_area);
    connect(&m_ticker, &FrameTicker::tick, this, &ZoomController::advance);
}

void ZoomController::setMotionEnabled(bool enabled)
{
    if (enabled == m_motionEnabled)
        return;
    m_motionEnabled = enabled;
    if (!enabled) {
        // A running zoom lands on its goal; a pan stops inside its limits.
        const bool zooming = m_zooming;
        const double goal = m_goalScale;
        const ZoomPoint pointer = m_zoomPointer;
        stopMotion(true);
        if (zooming)
            apply(zoomAt(m_zoomFrom, m_image, m_area, pointer, goal));
    }
    emit motionEnabledChanged();
}

double ZoomController::limitX() const
{
    return std::max(0.0, (displayWidth() - m_area.width) / 2);
}

double ZoomController::limitY() const
{
    return std::max(0.0, (displayHeight() - m_area.height) / 2);
}

// Ends a drag, a glide, an edge spring and a zoom spring where they are. `clampPan` brings a pan
// that was beyond its limit back inside (callers that re-place the image anyway pass false).
void ZoomController::stopMotion(bool clampPan)
{
    m_axisX.mode = Mode::Idle;
    m_axisY.mode = Mode::Idle;
    m_zooming = false;
    if (clampPan)
        apply(::panbooru::core::panBy(m_zoom, m_image, m_area, 0, 0));
    syncDrag();
    updateMoving();
}

// A drag in progress goes on from the pan something else just set.
void ZoomController::syncDrag()
{
    if (!m_dragging)
        return;
    m_axisX.raw = unbanded(m_zoom.x, limitX(), m_area.width);
    m_axisY.raw = unbanded(m_zoom.y, limitY(), m_area.height);
    m_samples.clear();
}

// Runs `act` (which stops all motion and re-places the image) and lets a zoom spring that was
// running go on from the new placement, at its speed, to the same goal.
template <typename Act> void ZoomController::keepingZoom(Act act)
{
    const bool zooming = m_zooming && m_motionEnabled;
    const double velocity = m_logScale.velocity;
    act();
    if (!zooming)
        return;
    m_logScale = {std::log(m_zoom.scale), velocity};
    m_zoomFrom = m_zoom;
    m_zooming = true;
    updateMoving();
}

void ZoomController::updateMoving()
{
    const bool moving =
        m_zooming || m_axisX.mode != Mode::Idle || m_axisY.mode != Mode::Idle;
    if (moving)
        m_ticker.start();
    else
        m_ticker.stop();
    if (moving == m_moving)
        return;
    m_moving = moving;
    emit movingChanged();
}

void ZoomController::setImageWidth(double width)
{
    width = std::max(width, 1.0);
    if (width == m_image.width)
        return;
    m_image.width = width;
    emit imageChanged();
    reset();
}

void ZoomController::setImageHeight(double height)
{
    height = std::max(height, 1.0);
    if (height == m_image.height)
        return;
    m_image.height = height;
    emit imageChanged();
    reset();
}

void ZoomController::setAreaWidth(double width)
{
    width = std::max(width, 1.0);
    if (width == m_area.width)
        return;
    keepingZoom([&] {
        stopMotion(true);
        m_area.width = width;
        emit areaChanged();
        refit();
    });
}

void ZoomController::setAreaHeight(double height)
{
    height = std::max(height, 1.0);
    if (height == m_area.height)
        return;
    keepingZoom([&] {
        stopMotion(true);
        m_area.height = height;
        emit areaChanged();
        refit();
    });
}

int ZoomController::percent() const
{
    return int(std::floor(m_zoom.scale * 100 + 0.5));
}

double ZoomController::baseline() const
{
    return initialScale(m_image, m_area);
}

bool ZoomController::canPan() const
{
    return displayWidth() > m_area.width + 0.5 || displayHeight() > m_area.height + 0.5;
}

double ZoomController::imageLeft() const
{
    return m_area.width / 2 + m_zoom.x - displayWidth() / 2;
}

double ZoomController::imageTop() const
{
    return m_area.height / 2 + m_zoom.y - displayHeight() / 2;
}

bool ZoomController::needsOriginal() const
{
    return panbooru::core::needsOriginal(m_image, m_zoom.scale);
}

void ZoomController::apply(const Zoom &zoom)
{
    // The user is "zoomed" once above the fit baseline; returning to it re-enables auto fit.
    const bool manual = zoom.scale > initialScale(m_image, m_area) + 1e-6;
    if (zoom.scale == m_zoom.scale && zoom.x == m_zoom.x && zoom.y == m_zoom.y &&
        manual == m_manual)
        return;
    m_zoom = zoom;
    m_manual = manual;
    emit zoomChanged();
}

void ZoomController::refit()
{
    // Area changes (panels opening, window resize): re-fit unless the user zoomed in.
    m_zoom = m_manual ? retainZoom(m_zoom, m_image, m_area) : initialZoom(m_image, m_area);
    m_manual = m_manual && m_zoom.scale > initialScale(m_image, m_area) + 1e-6;
    syncDrag();
    emit zoomChanged();
}

void ZoomController::reset()
{
    stopMotion(false);
    m_manual = false;
    m_zoom = initialZoom(m_image, m_area);
    syncDrag();
    emit zoomChanged();
}

void ZoomController::doubleClick(double x, double y)
{
    if (!m_motionEnabled) {
        apply(doubleClickZoom(m_zoom, m_image, m_area, {x, y}));
        return;
    }
    // While a zoom runs, the click counts from where that zoom is going.
    const Zoom from{m_zooming ? m_goalScale : m_zoom.scale, m_zoom.x, m_zoom.y};
    startZoom(doubleClickZoom(from, m_image, m_area, {x, y}).scale, x, y);
}

void ZoomController::wheel(double x, double y, double deltaY)
{
    if (!m_motionEnabled) {
        apply(wheelZoom(m_zoom, m_image, m_area, {x, y}, deltaY));
        return;
    }
    const Zoom from{m_zooming ? m_goalScale : m_zoom.scale, m_zoom.x, m_zoom.y};
    startZoom(wheelZoom(from, m_image, m_area, {x, y}, deltaY).scale, x, y);
}

// Sends the scale to `goalScale` on a spring, around the pointer at (x, y). A zoom already
// running keeps its speed.
void ZoomController::startZoom(double goalScale, double x, double y)
{
    if (!(goalScale > 0))
        return;
    const bool wasZooming = m_zooming;
    const MotionState logScale = m_logScale;
    stopMotion(true);
    if (!wasZooming && goalScale == m_zoom.scale)
        return;
    m_logScale = wasZooming ? logScale : MotionState{std::log(m_zoom.scale), 0};
    m_goalScale = goalScale;
    m_zoomPointer = {x, y};
    m_zoomFrom = m_zoom;
    m_zooming = true;
    updateMoving();
}

void ZoomController::pinchBy(double x, double y, double factor)
{
    if (!(factor > 0))
        return;
    stopMotion(true);
    apply(zoomAt(m_zoom, m_image, m_area, {x, y}, m_zoom.scale * factor));
    syncDrag();
}

void ZoomController::zoomTo(double scale, double x, double y)
{
    stopMotion(true);
    apply(zoomAt(m_zoom, m_image, m_area, {x, y}, scale));
    syncDrag();
}

void ZoomController::panBy(double dx, double dy)
{
    keepingZoom([&] {
        stopMotion(false);
        apply(::panbooru::core::panBy(m_zoom, m_image, m_area, dx, dy));
        syncDrag();
    });
}

void ZoomController::dragBegin()
{
    stopMotion(false);
    m_dragging = true;
    // Caught beyond a limit (mid spring-back): the band continues from what is shown.
    syncDrag();
}

void ZoomController::dragBy(double dx, double dy, double timeMs)
{
    if (!m_dragging || !std::isfinite(dx) || !std::isfinite(dy))
        return;
    if (!m_motionEnabled) {
        apply(::panbooru::core::panBy(m_zoom, m_image, m_area, dx, dy));
        return;
    }
    const double lx = limitX();
    const double ly = limitY();
    Zoom next = m_zoom;
    if (lx > 0) {
        m_axisX.raw += dx;
        next.x = banded(m_axisX.raw, lx, m_area.width);
    }
    if (ly > 0) {
        m_axisY.raw += dy;
        next.y = banded(m_axisY.raw, ly, m_area.height);
    }
    apply(next);
    if (m_zooming)
        m_zoomFrom = m_zoom; // a zoom running under the drag goes on from the dragged image
    m_samples.append({timeMs, m_zoom.x, m_zoom.y});
    while (m_samples.size() > 2 && timeMs - m_samples.at(1).time > velocityWindowMs)
        m_samples.removeFirst();
}

void ZoomController::dragEnd(double timeMs)
{
    if (!m_dragging)
        return;
    m_dragging = false;
    double vx = 0;
    double vy = 0;
    // The pointer's velocity over the last 80 ms; a pointer that rested before lift-off has none.
    if (m_samples.size() >= 2 && timeMs - m_samples.last().time <= velocityWindowMs) {
        const Sample &last = m_samples.last();
        qsizetype from = m_samples.size() - 2;
        for (qsizetype i = 0; i < m_samples.size() - 1; ++i) {
            if (last.time - m_samples.at(i).time <= velocityWindowMs) {
                from = i;
                break;
            }
        }
        const Sample &first = m_samples.at(from);
        const double dt = (last.time - first.time) / 1000;
        if (dt > 0) {
            vx = (last.x - first.x) / dt;
            vy = (last.y - first.y) / dt;
        }
    }
    m_samples.clear();
    if (!m_motionEnabled) {
        stopMotion(true);
        return;
    }
    const bool thrown = std::hypot(vx, vy) >= glideMinSpeed;
    releaseAxis(m_axisX, m_zoom.x, limitX(), vx, thrown);
    releaseAxis(m_axisY, m_zoom.y, limitY(), vy, thrown);
    updateMoving();
}

void ZoomController::releaseAxis(Axis &axis, double pan, double limit, double velocity,
                                 bool thrown)
{
    axis.mode = Mode::Idle;
    if (!(limit > 0))
        return;
    if (std::abs(pan) > limit) {
        axis.state = {pan, std::clamp(velocity, -edgeMaxSpeed, edgeMaxSpeed)};
        axis.edge = pan < 0 ? -limit : limit;
        axis.mode = Mode::Spring;
    } else if (thrown && velocity != 0) {
        axis.state = {pan, velocity};
        axis.mode = Mode::Glide;
    }
}

// One step of an axis' glide or edge spring; returns false once it is at rest.
bool ZoomController::stepAxis(Axis &axis, double &pan, double limit, double seconds)
{
    if (axis.mode == Mode::Glide) {
        axis.state = glideStep(axis.state, panFriction, seconds);
        if (std::abs(axis.state.value) > limit) {
            // Reached the edge: go on from it as a spring back to it.
            axis.edge = axis.state.value < 0 ? -limit : limit;
            axis.state.value = axis.edge;
            axis.state.velocity = std::clamp(axis.state.velocity, -edgeMaxSpeed, edgeMaxSpeed);
            axis.mode = Mode::Spring;
        } else if (std::abs(axis.state.velocity) < glideStopSpeed) {
            axis.mode = Mode::Idle;
        }
    } else if (axis.mode == Mode::Spring) {
        const double edge = axis.edge;
        axis.state = springStep(axis.state, edge, springTuning(Tuning::Soft), seconds);
        if (springSettled(axis.state, edge, 0.5, 10)) {
            axis.state = {edge, 0};
            axis.mode = Mode::Idle;
        }
    }
    pan = axis.state.value;
    return axis.mode != Mode::Idle;
}

void ZoomController::advance(double seconds)
{
    if (!m_moving || !(seconds > 0))
        return;
    if (m_zooming) {
        const double goal = std::log(m_goalScale);
        m_logScale = springStep(m_logScale, goal, springTuning(Tuning::Snappy), seconds);
        double scale = std::exp(m_logScale.value);
        if (springSettled(m_logScale, goal, 0.002, 0.04)) {
            scale = m_goalScale;
            m_zooming = false;
        }
        apply(zoomAt(m_zoomFrom, m_image, m_area, m_zoomPointer, scale));
        syncDrag();
    } else {
        Zoom next = m_zoom;
        if (m_axisX.mode != Mode::Idle)
            stepAxis(m_axisX, next.x, limitX(), seconds);
        if (m_axisY.mode != Mode::Idle)
            stepAxis(m_axisY, next.y, limitY(), seconds);
        apply(next);
    }
    updateMoving();
}
