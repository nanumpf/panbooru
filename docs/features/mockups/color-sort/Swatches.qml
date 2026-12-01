import QtQuick
import Panbooru

// The color filter: twelve swatches (eight hues, then white, gray, black). `selected` is an
// index or -1. Content colors, not theme tokens: they name the colors being searched for.
Row {
    id: root
    property int selected: -1
    property real size: 20
    spacing: 6
    readonly property var colors: [
        Qt.hsla(0.0, 0.62, 0.58, 1), Qt.hsla(0.07, 0.68, 0.58, 1), Qt.hsla(0.13, 0.66, 0.60, 1),
        Qt.hsla(0.30, 0.45, 0.52, 1), Qt.hsla(0.48, 0.48, 0.50, 1), Qt.hsla(0.60, 0.58, 0.60, 1),
        Qt.hsla(0.74, 0.45, 0.62, 1), Qt.hsla(0.90, 0.50, 0.66, 1),
        "#f2f2f2", "#8a8d93", "#1a1b1e"
    ]
    Repeater {
        model: root.colors
        Item {
            required property var modelData
            required property int index
            width: root.size; height: root.size
            Rectangle {
                anchors.fill: parent; anchors.margins: -3
                radius: width / 2
                color: "transparent"
                border.width: 1.5
                border.color: Theme.accent
                visible: root.selected === index
            }
            Rectangle {
                anchors.fill: parent; radius: width / 2
                color: modelData
                border.width: 1; border.color: "#26ffffff"
            }
        }
    }
}
