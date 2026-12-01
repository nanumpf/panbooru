import QtQuick
import Panbooru

// Tile-local confirmation: a small glass pill at the bottom center of the tile.
Rectangle {
    id: root
    property string text
    property string icon: "check"
    property color tint: "#7fd6a2"
    anchors.horizontalCenter: parent.horizontalCenter
    anchors.bottom: parent.bottom; anchors.bottomMargin: 10
    height: 28; radius: 14
    width: row.implicitWidth + 22
    color: "#d914171b"
    border.width: 1; border.color: Theme.glassBorder
    Row {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Icon { name: root.icon; size: 14; color: root.tint; anchors.verticalCenter: parent.verticalCenter }
        Text { text: root.text; color: "#e8ecf4"; font.pixelSize: 12; font.weight: Font.Medium
               font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
    }
}
