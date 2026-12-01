import QtQuick
import Panbooru

// GalleryTile's selection look: inset light-blue outline and the check badge at the top left.
Item {
    anchors.fill: parent
    Rectangle {
        anchors.fill: parent; anchors.margins: 1
        radius: Theme.squircleRadius - 3
        color: "transparent"; border.width: 2; border.color: "#bfd3f5"
    }
    Rectangle {
        x: 9; y: 9; width: 20; height: 20; radius: 10
        color: "#bfd3f5"
        Icon { anchors.centerIn: parent; name: "check"; size: 12; color: "#172238" }
    }
}
