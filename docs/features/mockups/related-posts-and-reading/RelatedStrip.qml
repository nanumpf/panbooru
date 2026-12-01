import QtQuick
import Panbooru
import "../kit"

// Bottom-edge glass strip with the post's family: parent first (marked), then the children in
// id order. The current post has a white ring. A trailing "Read" button opens reading mode.
Rectangle {
    id: root
    // [{a, hue, seed, parent, current}]
    property var items: []
    property string countText: ""
    property bool showRead: true
    property real thumbH: 62
    color: "#b3101318"
    border.width: 1
    border.color: "#1affffff"
    radius: 16
    width: content.width + 20
    readonly property bool hasParent: items.some(i => i.parent)
    height: thumbH + 20 + (hasParent ? 16 : 0)

    Row {
        id: content
        x: 10; anchors.bottom: parent.bottom; anchors.bottomMargin: 10
        spacing: 10
        Row {
            spacing: 6
            Repeater {
                model: root.items
                Item {
                    required property var modelData
                    // Extra room after the parent for its hairline.
                    readonly property real thumbW: Math.round(root.thumbH * modelData.a)
                    width: thumbW + (modelData.parent ? 12 : 0); height: root.thumbH
                    Tile {
                        width: parent.thumbW; height: parent.height
                        hue: modelData.hue; seed: modelData.seed; light: 0.48
                        radius: 12
                        dimmed: false
                        opacity: modelData.current ? 1 : 0.82
                    }
                    // Current post ring.
                    Rectangle {
                        visible: !!modelData.current
                        x: -3; y: -3; width: parent.thumbW + 6; height: parent.height + 6
                        radius: 14; color: "transparent"
                        border.width: 2; border.color: "white"
                    }
                    Text {
                        visible: !!modelData.parent
                        y: -17; width: parent.thumbW
                        horizontalAlignment: Text.AlignHCenter
                        text: qsTr("Parent")
                        color: Theme.textMuted; font.pixelSize: 10; font.family: Theme.fontFamily
                    }
                    // Parent: set apart from the children by a hairline after it.
                    Rectangle {
                        visible: !!modelData.parent
                        x: parent.thumbW + 8; width: 1; height: parent.height - 18
                        anchors.verticalCenter: parent.verticalCenter
                        color: "#30ffffff"
                    }
                }
            }
        }
        Rectangle {
            visible: root.showRead || root.countText !== ""
            width: 1; height: root.thumbH - 18; color: "#24ffffff"
            anchors.verticalCenter: parent.verticalCenter
        }
        Column {
            visible: root.countText !== "" || root.showRead
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Text {
                visible: root.countText !== ""
                text: root.countText
                color: Theme.textMuted; font.pixelSize: 11; font.family: Theme.fontFamily
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Rectangle {
                visible: root.showRead
                width: readRow.width + 22; height: 30; radius: 9
                color: "#1fffffff"
                Row {
                    id: readRow
                    anchors.centerIn: parent
                    spacing: 6
                    Icon { name: "book-image"; size: 15; color: "white"; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: qsTr("Read"); color: "white"; font.pixelSize: 12; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                }
            }
        }
    }
}
