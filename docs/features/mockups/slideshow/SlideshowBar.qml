import QtQuick
import Panbooru

// Slideshow control: play/pause, previous/next, interval chip, position, stop. A hairline along
// the bottom edge fills over the current interval.
Rectangle {
    id: root
    property bool playing: true
    property string interval: "5 s"
    property string position: "12 / 240"
    property real progress: 0.4
    property bool intervalOpen: false
    property bool shuffle: false
    color: "#b3101318"
    border.width: 1
    border.color: "#1affffff"
    radius: 16
    width: row.width + 20
    height: 52
    clip: true

    component Btn: Item {
        property string iconName
        property bool on: false
        width: 34; height: 34
        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        Rectangle { anchors.fill: parent; radius: 9; color: parent.on ? "#24ffffff" : "transparent" }
        Icon { anchors.centerIn: parent; name: parent.iconName; size: 18; color: "white" }
    }

    Row {
        id: row
        x: 10
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: -1
        spacing: 4
        Btn { iconName: "left" }
        Btn { iconName: root.playing ? "pause" : "play" }
        Btn { iconName: "right" }
        Item { width: 4; height: 1 }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: chip.width + 18; height: 28; radius: 8
            color: root.intervalOpen ? "#33ffffff" : "#1fffffff"
            Row {
                id: chip
                anchors.centerIn: parent
                spacing: 4
                Text { text: root.interval; color: "white"; font.pixelSize: 12; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter; font.features: { "tnum": 1 } }
            }
        }
        Btn { iconName: "shuffle"; visible: root.shuffle; on: true }
        Item { width: 6; height: 1 }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: root.position
            color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
            font.features: { "tnum": 1 }
        }
        Item { width: 6; height: 1 }
        Rectangle { width: 1; height: 20; color: "#24ffffff"; anchors.verticalCenter: parent.verticalCenter }
        Btn { iconName: "x" }
    }

    // Interval hairline.
    Rectangle {
        x: 16; width: parent.width - 32; height: 2; radius: 1
        anchors.bottom: parent.bottom; anchors.bottomMargin: 5
        color: "#1affffff"
        Rectangle { width: parent.width * root.progress; height: parent.height; radius: 1; color: "#ccffffff" }
    }
}
