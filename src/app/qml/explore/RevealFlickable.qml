import QtQuick
import Panbooru

// A vertical Flickable that keeps one item in view: `reveal(item)` scrolls as little as needed to
// show it with `margin` around it, its top when it is taller than the view, and follows while the
// content or the view changes its height, until something else scrolls. It only scrolls and clips
// when the content doesn't fit.
Flickable {
    id: root

    property real margin: 10
    property Item revealed: null
    property bool _own: false
    property real _placed: 0             // where _follow scrolled to
    property real _end: 0                // the last contentY, as of the last change of a height

    function reveal(item) {
        // Only here: while it follows, a scroll that starts must be able to take over.
        if (item && item.visible) {
            wheel.stop();
            cancelFlick();
        }
        revealed = item;
        _follow();
    }

    function _resized() {
        _end = contentHeight - height;
        _follow();
    }

    function _follow() {
        if (!revealed || !revealed.visible)
            return;
        const top = revealed.mapToItem(contentItem, 0, 0).y - margin;
        const bottom = top + revealed.height + 2 * margin;
        let y = contentY;
        if (bottom > y + height)
            y = bottom - height;
        if (top < y)
            y = top;
        _own = true;
        _placed = Math.max(0, Math.min(y, contentHeight - height));
        contentY = _placed;
        _own = false;
    }

    interactive: contentHeight > height
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    onContentHeightChanged: _resized()
    onHeightChanged: _resized()
    // Scrolled by hand, unless a height is just changing: Flickable then moves to the new end by
    // itself, before it says so. It also rounds contentY.
    onContentYChanged: {
        if (!_own && Math.abs(contentY - _placed) >= 1 && contentHeight - height === _end)
            revealed = null;
    }

    WheelScroller { id: wheel; flickable: root }
}
