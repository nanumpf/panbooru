#pragma once

#include <QString>

namespace panbooru::core
{

/// Port of `playable.ts`. Media types are matched on their base (parameters after `;` ignored,
/// case-insensitive).

/// True for video types the viewer can play (`video/mp4`).
bool playable(const QString &type);
/// True for animated image types (`image/gif`, `image/apng`, `image/webp`).
bool isAnimatedMedia(const QString &type);
/// Media type for a URL path by extension, or an empty string when unknown.
QString mediaTypeForPath(const QString &pathname);

} // namespace panbooru::core
