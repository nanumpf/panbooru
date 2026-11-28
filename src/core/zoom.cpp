#include "core/zoom.h"

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

namespace
{

constexpr double displayWidth = 1920;
constexpr double displayHeight = 1080;

double clamp(double value, double min, double max)
{
    return std::min(max, std::max(min, value));
}

Zoom place(ZoomSize image, ZoomSize area, double scale, double centerX, double centerY)
{
    const double limitX = std::max(0.0, (image.width * scale - area.width) / 2);
    const double limitY = std::max(0.0, (image.height * scale - area.height) / 2);
    return {scale, clamp(centerX - area.width / 2, -limitX, limitX),
            clamp(centerY - area.height / 2, -limitY, limitY)};
}

} // namespace

double initialScale(ZoomSize image, ZoomSize area)
{
    const double contain = std::min(area.width / image.width, area.height / image.height);
    if (image.width >= containMinWidth || image.height >= containMinHeight)
        return contain;
    return std::min(1.0, contain);
}

Zoom initialZoom(ZoomSize image, ZoomSize area)
{
    return {initialScale(image, area), 0, 0};
}

ZoomPoint imageCoordinate(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer)
{
    const double left = area.width / 2 + zoom.x - (image.width * zoom.scale) / 2;
    const double top = area.height / 2 + zoom.y - (image.height * zoom.scale) / 2;
    return {(pointer.x - left) / zoom.scale, (pointer.y - top) / zoom.scale};
}

Zoom zoomAt(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer, double scale)
{
    const double next = clamp(scale, initialScale(image, area), maxScale);
    const ZoomPoint point = imageCoordinate(zoom, image, area, pointer);
    const double left = pointer.x - point.x * next;
    const double top = pointer.y - point.y * next;
    return place(image, area, next, left + (image.width * next) / 2,
                 top + (image.height * next) / 2);
}

Zoom doubleClickZoom(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer)
{
    const double baseline = initialScale(image, area);
    if (zoom.scale > baseline + 1e-6)
        return initialZoom(image, area);
    return zoomAt(zoom, image, area, pointer, baseline >= 1 ? baseline * 2 : 1);
}

Zoom panBy(const Zoom &zoom, ZoomSize image, ZoomSize area, double dx, double dy)
{
    const double scale = clamp(zoom.scale, initialScale(image, area), maxScale);
    return place(image, area, scale, area.width / 2 + zoom.x + dx, area.height / 2 + zoom.y + dy);
}

Zoom wheelZoom(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer, double deltaY)
{
    return zoomAt(zoom, image, area, pointer, zoom.scale * std::exp(-deltaY * 0.002));
}

Zoom retainZoom(const Zoom &zoom, ZoomSize image, ZoomSize area)
{
    return place(image, area, std::min(maxScale, zoom.scale), area.width / 2 + zoom.x,
                 area.height / 2 + zoom.y);
}

bool needsOriginal(ZoomSize image, double scale)
{
    const double factor = std::min({1.0, displayWidth / image.width, displayHeight / image.height});
    const double width = image.width * factor;
    const double height = image.height * factor;
    return scale * image.width > width + 0.5 || scale * image.height > height + 0.5;
}

} // namespace panbooru::core
