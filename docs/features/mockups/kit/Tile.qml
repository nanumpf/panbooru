import QtQuick
import Panbooru

// Gallery thumbnail: placeholder art in the app's squircle, optional favorite outline,
// selection check and video badge, matching explore/GalleryTile.qml.
Item {
    id: root
    property real hue: 0.6
    property int seed: 1
    property real light: 0.45
    property real sat: 0.45
    property bool favorite: false
    property bool selected: false
    property bool video: false
    property bool dimmed: false
    property real radius: Theme.squircleRadius
    SquircleMask {
        anchors.fill: parent
        radius: root.radius
        outlined: root.favorite
        Art { anchors.fill: parent; hue: root.hue; seed: root.seed; light: root.light; sat: root.sat }
    }
    Rectangle {
        visible: root.selected
        anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 9
        width: 22; height: 22; radius: 11
        color: Theme.blue
        Icon { anchors.centerIn: parent; name: "check"; size: 14; color: "#10192a" }
    }
    Rectangle {
        visible: root.video
        anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 9
        width: 26; height: 20; radius: 6; color: "#8714171b"
        Icon { anchors.centerIn: parent; name: "play"; size: 12; color: Theme.text }
    }
    Rectangle { visible: root.dimmed; anchors.fill: parent; radius: root.radius * 0.6; color: "#b00c0d10" }
}
