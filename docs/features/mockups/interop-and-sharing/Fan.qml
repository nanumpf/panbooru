import QtQuick
import Panbooru
import "../kit"

// Static AlbumFan (collections/AlbumFan.qml geometry) with placeholder art.
Item {
    id: root
    property real sheetWidth: 145
    property real sheetHeight: 165
    property var hues: [0.58, 0.08, 0.9, 0.35]
    property bool hovered: false
    width: sheetWidth + 8; height: sheetHeight + 15
    Repeater {
        model: 3
        Item {
            required property int index
            readonly property int layerNo: 3 - index
            width: root.sheetWidth; height: root.sheetHeight
            x: 3
            y: root.height - height - (root.hovered ? [0, 5, 10, 14][layerNo] : [0, 3, 5, 7][layerNo])
            transformOrigin: Item.Bottom
            rotation: layerNo * (root.hovered ? 3 : 2)
            Tile { anchors.fill: parent; radius: 14; hue: root.hues[layerNo]; seed: 30 + layerNo; light: 0.4 }
        }
    }
    Tile { x: 3; y: root.height - height; width: root.sheetWidth; height: root.sheetHeight; radius: 14
           hue: root.hues[0]; seed: 31; light: 0.5 }
}
