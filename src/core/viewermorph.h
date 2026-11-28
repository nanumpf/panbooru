#pragma once

#include <QString>

namespace panbooru::core
{

/// Pure math of `viewer-morph.ts`: the thumbnail-to-viewer transition. DOM-dependent helpers
/// (element rects, canvas backdrop, user-agent checks) are not ported; QML measures its own items.

struct MorphRect {
    double left = 0;
    double top = 0;
    double width = 0;
    double height = 0;
    bool operator==(const MorphRect &other) const = default;
};

/// Translate and non-uniform scale applied with transform origin at the top-left.
struct MorphTransform {
    double tx = 0;
    double ty = 0;
    double sx = 1;
    double sy = 1;
    bool operator==(const MorphTransform &other) const = default;
};

/// Matches `backdrop-v1` in the server's `derivative.ts`.
inline constexpr int morphMs = 420;
inline constexpr const char *morphEase = "cubic-bezier(0.16, 1, 0.3, 1)";
inline constexpr double backdropRecipeEdge = 48;
inline constexpr double backdropRecipeBlur = 6;
inline constexpr double backdropRecipeQuality = 0.4;

/// Transform that maps a box laid out at `to` so it visually matches `from` (FLIP).
MorphTransform flipTransform(const MorphRect &from, const MorphRect &to);
/// Maps a stage placed at `placed` with natural size `size` onto the `origin` tile.
MorphTransform morphFromOrigin(const MorphRect &origin, double placedLeft, double placedTop,
                               double width, double height);
/// Resting transform at a uniform zoom scale.
MorphTransform morphRest(double scale);

/// CSS-like state strings, as the web client builds them.
struct MorphState {
    QString transform;
    QString clipPath;
    bool operator==(const MorphState &other) const = default;
};

/// Numeric form of `morphTileState`: one uniform scale, translate between centers, and the
/// squircle clip rectangle (inset into the display box) with its corner radius, all in the
/// display box's local coordinates. QML can animate these directly.
struct MorphTileGeometry {
    double tx = 0;
    double ty = 0;
    double scale = 1;
    double insetX = 0;
    double insetY = 0;
    double clipWidth = 0;
    double clipHeight = 0;
    double clipRadius = 0;
};

MorphState morphDisplayState(const MorphRect &display);
MorphState morphTileState(const MorphRect &tile, const MorphRect &display, double radius);
MorphTileGeometry morphTileGeometry(const MorphRect &tile, const MorphRect &display, double radius);

} // namespace panbooru::core
