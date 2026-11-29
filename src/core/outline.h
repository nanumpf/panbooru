#pragma once

#include <QList>
#include <QString>

#include "core/squircle.h"

#include <optional>

namespace panbooru::core
{

/// Port of `outline.ts`: concentric colored rings around a thumbnail.

struct TileOutline {
    QString key;
    QString color;
    std::optional<QString> label;
};

/// Thickness of the colored band, and of the dark band just inside it.
inline constexpr double outlineBand = 2;

inline constexpr const char *outlineColorSelected = "#bfd3f5";
inline constexpr const char *outlineColorFavorite = "#d86d7d";
inline constexpr const char *outlineColorLastViewed = "#e2b84a";

struct OutlineRing {
    QString key;
    std::optional<QString> label;
    QString stroke;
    QString colorPath;
    QString shadePath;
};

/// Rings, outermost first; each is a colored band at the tile edge plus a dark band inside it.
/// `radius` is the tile's corner radius (0 for square tiles).
QList<OutlineRing> outlineRings(double width, double height, const QList<TileOutline> &outlines,
                                double radius = squircleRadius);

} // namespace panbooru::core
