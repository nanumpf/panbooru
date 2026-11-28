#include "zoomcontroller.h"

#include <algorithm>
#include <cmath>

using namespace panbooru::core;

ZoomController::ZoomController(QObject *parent) : QObject(parent)
{
    m_zoom = initialZoom(m_image, m_area);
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
    m_area.width = width;
    emit areaChanged();
    refit();
}

void ZoomController::setAreaHeight(double height)
{
    height = std::max(height, 1.0);
    if (height == m_area.height)
        return;
    m_area.height = height;
    emit areaChanged();
    refit();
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
    emit zoomChanged();
}

void ZoomController::reset()
{
    m_manual = false;
    m_zoom = initialZoom(m_image, m_area);
    emit zoomChanged();
}

void ZoomController::doubleClick(double x, double y)
{
    apply(doubleClickZoom(m_zoom, m_image, m_area, {x, y}));
}

void ZoomController::wheel(double x, double y, double deltaY)
{
    apply(wheelZoom(m_zoom, m_image, m_area, {x, y}, deltaY));
}

void ZoomController::pinchBy(double x, double y, double factor)
{
    if (!(factor > 0))
        return;
    apply(zoomAt(m_zoom, m_image, m_area, {x, y}, m_zoom.scale * factor));
}

void ZoomController::zoomTo(double scale, double x, double y)
{
    apply(zoomAt(m_zoom, m_image, m_area, {x, y}, scale));
}

void ZoomController::panBy(double dx, double dy)
{
    apply(::panbooru::core::panBy(m_zoom, m_image, m_area, dx, dy));
}
