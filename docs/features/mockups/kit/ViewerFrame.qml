import QtQuick
import Panbooru

// The immersive viewer: image-derived dimmed backdrop, the image centered, and the real
// viewer/ViewerChrome.qml controls. `panelWidth` > 0 reserves a right side panel slot (`panel`).
Rectangle {
    id: root
    width: 1440; height: 900
    color: "#000000"
    property real hue: 0.62
    property int seed: 11
    property real aspect: 0.72
    property real panelWidth: 0
    property bool favorite: false
    property alias chrome: chromeItem
    property alias image: img
    default property alias overlays: top.data
    property alias panel: panelSlot.data

    Item {
        anchors.fill: parent
        Art { anchors.fill: parent; hue: root.hue; seed: root.seed; light: 0.3; opacity: 0.45; scale: 1.2 }
        Rectangle { anchors.fill: parent; color: "#b00c0d10" }
    }
    Item {
        id: stage
        width: parent.width - root.panelWidth; height: parent.height
        Art {
            id: img
            readonly property real fitH: Math.min(stage.height - 60, (stage.width - 160) / root.aspect)
            height: fitH; width: fitH * root.aspect
            anchors.centerIn: parent
            hue: root.hue; seed: root.seed; light: 0.5
        }
    }
    ViewerChrome {
        id: chromeItem
        anchors.fill: parent
        reservedRight: root.panelWidth
        panelOpen: root.panelWidth > 0
        favorite: root.favorite
        canPrev: true; canNext: true
    }
    Item {
        id: panelSlot
        visible: root.panelWidth > 0
        x: parent.width - root.panelWidth; width: root.panelWidth; height: parent.height
    }
    Item { id: top; anchors.fill: parent }
}
