#include "hovertarget.h"

namespace panbooru::core
{

KeyTarget resolveKeyTarget(const KeyTargetInput &input,
                           const std::function<bool(const QString &)> &isSelected)
{
    const QString tile =
        !input.hoveredId.isEmpty() && input.pointerMoved ? input.hoveredId : input.focusedId;
    if (!tile.isEmpty()) {
        if (input.hasSelection && isSelected && isSelected(tile))
            return {KeyTargetKind::Selection, {}};
        return {KeyTargetKind::Post, tile};
    }
    if (input.hasSelection)
        return {KeyTargetKind::Selection, {}};
    return {};
}

} // namespace panbooru::core
