#pragma once

#include <QString>

#include <functional>

namespace panbooru::core
{

/// Which posts a gallery action key (favorite, album, download) acts on, outside the viewer and
/// outside text entry (docs/features/drag-and-hover-actions.md, "Keys act on the hovered tile").

enum class KeyTargetKind { None, Post, Selection };

struct KeyTarget {
    KeyTargetKind kind = KeyTargetKind::None;
    QString id; ///< the post for `Post`; empty otherwise

    bool operator==(const KeyTarget &) const = default;
};

struct KeyTargetInput {
    QString hoveredId;          ///< tile under the pointer; empty when none
    bool pointerMoved = false;  ///< the pointer moved since the gallery last scrolled
    QString focusedId;          ///< tile with keyboard focus; empty when none
    bool hasSelection = false;  ///< multi-select is on and something is selected
};

/// First match wins: the hovered tile (only once the pointer has moved since the last scroll, so
/// a tile that slid under a still pointer is not chosen), else the focused tile; a chosen tile
/// that is selected stands for the whole selection, like a drag. With no tile, a selection is the
/// target; otherwise nothing.
KeyTarget resolveKeyTarget(const KeyTargetInput &input,
                           const std::function<bool(const QString &)> &isSelected);

} // namespace panbooru::core
