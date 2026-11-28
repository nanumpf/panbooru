#pragma once

#include <QLocale>
#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// Production squircle radius. Mirrors `squircleRadius` in the web client's `justify.ts`.
inline constexpr double squircleRadius = 23;

/// Formats a number the way JavaScript's `String(n)` does for the magnitudes used here:
/// shortest round-trip digits, no exponent, `-0` printed as `0`.
QString jsNumber(double value);

/// Rounds half up to two decimals like `Math.round(v * 100) / 100` in the web client.
double roundTwoDecimals(double value);

/// Port of `squirclePath` from `justify.ts`: an SVG path of the squircle outline.
QString squirclePath(double width, double height, double radius = squircleRadius, double ox = 0,
                     double oy = 0);

/// Port of `favoriteOutline`: inset squircle for the favorite stroke.
QString favoriteOutline(double width, double height, double radius = squircleRadius);

/// Port of `selectionOutline`: outer tile path plus the inset path (use even-odd fill).
QString selectionOutline(double width, double height, double stroke = 3,
                         double radius = squircleRadius);

} // namespace panbooru::core
