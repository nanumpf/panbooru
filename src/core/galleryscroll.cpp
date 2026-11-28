#include "core/galleryscroll.h"

#include <cmath>

namespace panbooru::core
{

double galleryScrollDelta(double rowTop, double rowBottom, double viewTop, double viewBottom)
{
    const double viewCenter = (viewTop + viewBottom) / 2;
    const double rowCenter = (rowTop + rowBottom) / 2;
    const double delta = rowCenter - viewCenter;
    return std::abs(delta) >= 0.5 ? delta : 0;
}

} // namespace panbooru::core
