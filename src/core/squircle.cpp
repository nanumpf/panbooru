#include "core/squircle.h"

#include <algorithm>
#include <cmath>

namespace panbooru::core
{

namespace
{
constexpr double squircleControl = 0.75;

QString n(double value)
{
    return jsNumber(roundTwoDecimals(value));
}
} // namespace

QString jsNumber(double value)
{
    if (value == 0)
        return QStringLiteral("0");
    return QString::number(value, 'f', QLocale::FloatingPointShortest);
}

double roundTwoDecimals(double value)
{
    return std::floor(value * 100 + 0.5) / 100;
}

QString squirclePath(double width, double height, double radius, double ox, double oy)
{
    const double w = std::max(width, 0.0);
    const double h = std::max(height, 0.0);
    const double r = std::max(0.0, std::min({radius, w / 2, h / 2}));
    const double k = squircleControl;
    const QStringList parts = {
        QStringLiteral("M %1 %2").arg(n(ox + r), n(oy)),
        QStringLiteral("H %1").arg(n(ox + w - r)),
        QStringLiteral("C %1 %2 %3 %4 %5 %6")
            .arg(n(ox + w - r * (1 - k)), n(oy), n(ox + w), n(oy + r * (1 - k)), n(ox + w),
                 n(oy + r)),
        QStringLiteral("V %1").arg(n(oy + h - r)),
        QStringLiteral("C %1 %2 %3 %4 %5 %6")
            .arg(n(ox + w), n(oy + h - r * (1 - k)), n(ox + w - r * (1 - k)), n(oy + h),
                 n(ox + w - r), n(oy + h)),
        QStringLiteral("H %1").arg(n(ox + r)),
        QStringLiteral("C %1 %2 %3 %4 %5 %6")
            .arg(n(ox + r * (1 - k)), n(oy + h), n(ox), n(oy + h - r * (1 - k)), n(ox),
                 n(oy + h - r)),
        QStringLiteral("V %1").arg(n(oy + r)),
        QStringLiteral("C %1 %2 %3 %4 %5 %6")
            .arg(n(ox), n(oy + r * (1 - k)), n(ox + r * (1 - k)), n(oy), n(ox + r), n(oy)),
        QStringLiteral("Z"),
    };
    return parts.join(QLatin1Char(' '));
}

QString favoriteOutline(double width, double height, double radius)
{
    return squirclePath(std::max(0.0, width - 2), std::max(0.0, height - 2),
                        std::max(0.0, radius - 1));
}

QString selectionOutline(double width, double height, double stroke, double radius)
{
    const double inset = std::max(0.0, stroke);
    const QString outer = squirclePath(width, height, radius);
    const QString inner =
        squirclePath(std::max(0.0, width - inset * 2), std::max(0.0, height - inset * 2),
                     std::max(0.0, radius - inset), inset, inset);
    return outer + QLatin1Char(' ') + inner;
}

} // namespace panbooru::core
