#pragma once

namespace panbooru::core
{

/// Port of `zoom.ts`. Pure viewer zoom/pan math; `x`/`y` are offsets of the image center from the
/// area center, in area pixels.
inline constexpr double containMinWidth = 1920;
inline constexpr double containMinHeight = 1080;
inline constexpr double maxScale = 8;

struct ZoomSize {
    double width = 0;
    double height = 0;
};

struct ZoomPoint {
    double x = 0;
    double y = 0;
};

struct Zoom {
    double scale = 1;
    double x = 0;
    double y = 0;
};

double initialScale(ZoomSize image, ZoomSize area);
Zoom initialZoom(ZoomSize image, ZoomSize area);
ZoomPoint imageCoordinate(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer);
Zoom zoomAt(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer, double scale);
Zoom doubleClickZoom(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer);
Zoom panBy(const Zoom &zoom, ZoomSize image, ZoomSize area, double dx, double dy);
Zoom wheelZoom(const Zoom &zoom, ZoomSize image, ZoomSize area, ZoomPoint pointer, double deltaY);
Zoom retainZoom(const Zoom &zoom, ZoomSize image, ZoomSize area);
/// True once the display derivative (1920x1080 box) would be upscaled at `scale`.
bool needsOriginal(ZoomSize image, double scale);

} // namespace panbooru::core
