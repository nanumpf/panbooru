#include "core/outline.h"

#include "core/squircle.h"

#include <algorithm>

namespace panbooru::core
{

namespace
{
QString ring(double width, double height, double inset, double radius)
{
    return squirclePath(std::max(0.0, width - inset * 2), std::max(0.0, height - inset * 2),
                        std::max(0.0, radius - inset), inset, inset);
}
} // namespace

QList<OutlineRing> outlineRings(double width, double height, const QList<TileOutline> &outlines,
                                double radius)
{
    const double step = outlineBand * 2;
    QList<OutlineRing> rings;
    for (qsizetype index = 0; index < outlines.size(); ++index) {
        const TileOutline &outline = outlines[index];
        const double colored = double(index) * step + outlineBand / 2;
        const double shaded = colored + outlineBand;
        rings.push_back({outline.key, outline.label, outline.color, ring(width, height, colored, radius),
                      ring(width, height, shaded, radius)});
    }
    return rings;
}

} // namespace panbooru::core
