#include "core/outline.h"

#include "core/squircle.h"

#include <algorithm>

namespace panbooru::core
{

namespace
{
QString ring(double width, double height, double inset)
{
    return squirclePath(std::max(0.0, width - inset * 2), std::max(0.0, height - inset * 2),
                        std::max(0.0, squircleRadius - inset), inset, inset);
}
} // namespace

QList<OutlineRing> outlineRings(double width, double height, const QList<TileOutline> &outlines)
{
    const double step = outlineBand * 2;
    QList<OutlineRing> rings;
    for (qsizetype index = 0; index < outlines.size(); ++index) {
        const TileOutline &outline = outlines[index];
        const double colored = double(index) * step + outlineBand / 2;
        const double shaded = colored + outlineBand;
        rings.append({outline.key, outline.label, outline.color, ring(width, height, colored),
                      ring(width, height, shaded)});
    }
    return rings;
}

} // namespace panbooru::core
