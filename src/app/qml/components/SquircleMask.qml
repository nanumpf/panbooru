import QtQuick
import Panbooru

// Clips arbitrary content (a video output, a fan of covers, ...) to the squircle shape.
// The content is rendered through a ShaderEffectSource, so prefer SquircleImage for plain images.
//   SquircleMask { width: 200; height: 200; Rectangle { anchors.fill: parent; color: "teal" } }
Item {
    id: root

    default property alias content: holder.data
    property real radius: Theme.squircleRadius
    property color backgroundColor: Theme.tileBg
    property bool outlined: false
    property color outlineColor: Theme.favoriteOutline
    property real outlineWidth: Theme.favoriteOutlineWidth

    Item {
        id: holder
        anchors.fill: parent
    }

    ShaderEffectSource {
        id: capture
        sourceItem: holder
        hideSource: true
        live: true
        visible: false
        smooth: true
    }

    SquircleEffect {
        anchors.fill: parent
        source: capture
        radius: root.radius
        backgroundColor: root.backgroundColor
        outlineColor: root.outlineColor
        outlineWidth: root.outlined ? root.outlineWidth : 0
    }
}
