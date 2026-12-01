import QtQuick
import Panbooru

// Static copy of GalleryTile's hover actions (book-image, heart), top-right.
Row {
    id: root
    property bool favorite: false
    property bool inTarget: false
    property bool pulse: false
    anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 7
    spacing: 5
    Rectangle {
        width: 29; height: 29; radius: 9
        color: root.inTarget ? "#79c496" : "#9c10131c"
        Icon { anchors.centerIn: parent; name: "book-image"; size: 16; color: root.inTarget ? "#10261a" : "white" }
    }
    Rectangle {
        width: 29; height: 29; radius: 9
        color: "#9c10131c"
        Rectangle {
            visible: root.pulse
            anchors.centerIn: parent
            width: 39; height: 39; radius: 13
            color: "transparent"; border.width: 2; border.color: Qt.alpha(Theme.red, 0.45)
        }
        Icon { anchors.centerIn: parent; name: root.favorite ? "heart-fill" : "heart"; size: 16
               scale: root.pulse ? 1.18 : 1
               color: root.favorite ? Theme.red : "white" }
    }
}
