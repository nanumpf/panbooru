import QtQuick
import Panbooru
import "../kit"

// Close-up, bottom-left corner of the viewer in two states. Left: at rest, a quiet "Sample" chip
// with the original's download ring. Right: hovered, with "Load original" and a tooltip that
// says why a lower tier is showing.
Rectangle {
    width: 1440; height: 420
    color: "#000000"

    component Corner: Item {
        id: corner
        property bool hovered: false
        width: 712; height: 420
        clip: true
        Art { x: -60; y: -200; width: 900; height: 700; hue: 0.33; seed: 14; light: 0.3; opacity: 0.45; scale: 1.2 }
        Rectangle { anchors.fill: parent; color: "#b00c0d10" }
        Art { x: 130; y: -260; width: 520; height: 640; hue: 0.33; seed: 14; light: 0.5 }
        LowTierChip {
            x: 20; anchors.bottom: parent.bottom; anchors.bottomMargin: 20
            hovered: corner.hovered
            progress: corner.hovered ? 0.62 : 0.35
        }
        Rectangle {
            visible: corner.hovered
            x: 20; anchors.bottom: parent.bottom; anchors.bottomMargin: 58
            width: tipCol.width + 20; height: tipCol.height + 12; radius: 8
            color: "#f2181b21"; border.width: 1; border.color: Theme.popupBorder
            Column {
                id: tipCol
                x: 10; y: 6
                spacing: 2
                Text { text: qsTr("Sample, 1280 × 1829"); color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
                Text { text: qsTr("Original 6.2 MB, about 9 s at the current speed"); color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily }
            }
        }
        Text {
            anchors.right: parent.right; anchors.rightMargin: 18; y: 16
            text: corner.hovered ? qsTr("Hovered") : qsTr("At rest")
            color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
        }
    }

    Corner { x: 0 }
    Rectangle { x: 712; width: 16; height: parent.height; color: Theme.background }
    Corner { x: 728; hovered: true }
}
