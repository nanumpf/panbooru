#include "core/viewermorph.h"

#include "core/squircle.h"

#include <algorithm>

namespace panbooru::core
{

MorphTransform flipTransform(const MorphRect &from, const MorphRect &to)
{
    return {from.left - to.left, from.top - to.top, from.width / std::max(to.width, 1.0),
            from.height / std::max(to.height, 1.0)};
}

MorphTransform morphFromOrigin(const MorphRect &origin, double placedLeft, double placedTop,
                               double width, double height)
{
    return {origin.left - placedLeft, origin.top - placedTop, origin.width / std::max(width, 1.0),
            origin.height / std::max(height, 1.0)};
}

MorphTransform morphRest(double scale)
{
    return {0, 0, scale, scale};
}

MorphState morphDisplayState(const MorphRect &display)
{
    return {QStringLiteral("translate(0px, 0px) scale(1)"),
            QStringLiteral("path('%1')").arg(squirclePath(display.width, display.height, 0))};
}

MorphTileGeometry morphTileGeometry(const MorphRect &tile, const MorphRect &display, double radius)
{
    const double scale = std::max(tile.width / std::max(display.width, 1.0),
                                  tile.height / std::max(display.height, 1.0));
    const double insetX = std::max(0.0, (display.width - tile.width / scale) / 2);
    const double insetY = std::max(0.0, (display.height - tile.height / scale) / 2);
    return {tile.left + tile.width / 2 - (display.left + display.width / 2),
            tile.top + tile.height / 2 - (display.top + display.height / 2),
            scale,
            insetX,
            insetY,
            display.width - insetX * 2,
            display.height - insetY * 2,
            radius / scale};
}

MorphState morphTileState(const MorphRect &tile, const MorphRect &display, double radius)
{
    const MorphTileGeometry g = morphTileGeometry(tile, display, radius);
    return {QStringLiteral("translate(%1px, %2px) scale(%3)")
                .arg(jsNumber(g.tx), jsNumber(g.ty), jsNumber(g.scale)),
            QStringLiteral("path('%1')")
                .arg(squirclePath(g.clipWidth, g.clipHeight, g.clipRadius, g.insetX, g.insetY))};
}

} // namespace panbooru::core
