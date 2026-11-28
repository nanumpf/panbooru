import QtQuick
import Panbooru

// Keyboard focus outline, drawn outside the parent: 2px, offset 3px (as in layout.css).
Rectangle {
    property real baseRadius: Theme.radiusControl
    property bool shown: false

    anchors.fill: parent
    anchors.margins: -(Theme.focusRingOffset + Theme.focusRingWidth)
    radius: baseRadius + Theme.focusRingOffset + Theme.focusRingWidth
    color: "transparent"
    border.width: Theme.focusRingWidth
    border.color: Theme.focus
    visible: shown
    antialiasing: true
}
