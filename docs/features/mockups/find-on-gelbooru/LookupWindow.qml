import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// The lookup window: your image at the left, what is happening or was found at the right.
PopupSurface {
    id: root
    property string title: "Find on Gelbooru"
    property string footer: ""
    property string action: ""          // a button before Close
    property bool video: false
    property bool unreadable: false
    property real seedWidth: 150
    property real bodyHeight: 200
    default property alias body: slot.data
    width: 620
    height: col.implicitHeight + 48
    radius: Theme.radiusDialog
    color: Theme.dialogBg
    border.color: Theme.dialogBorder
    shadowStrength: 0.6

    ColumnLayout {
        id: col
        x: 26; y: 24; width: parent.width - 52
        spacing: 0
        Text { text: root.title; color: "#e4e8f0"; font.pixelSize: 19; font.weight: Font.Medium; font.family: Theme.fontFamily }
        RowLayout {
            Layout.topMargin: 16
            Layout.fillWidth: true
            spacing: 22
            Tile {
                visible: !root.unreadable
                Layout.preferredWidth: root.seedWidth; Layout.preferredHeight: root.bodyHeight
                hue: 0.62; seed: 77; light: 0.42; video: root.video
            }
            Rectangle {
                visible: root.unreadable
                Layout.preferredWidth: root.seedWidth; Layout.preferredHeight: root.bodyHeight
                radius: 16; color: Theme.fieldBg
                Icon { anchors.centerIn: parent; name: "image"; size: 26; color: Theme.textFaint }
            }
            Item { id: slot; Layout.fillWidth: true; Layout.preferredHeight: root.bodyHeight }
        }
        RowLayout {
            Layout.topMargin: 18
            Layout.fillWidth: true
            spacing: 8
            Text { Layout.fillWidth: true; text: root.footer; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
            PbButton { visible: root.action !== ""; text: root.action; variant: "primary" }
            PbButton { text: "Close" }
        }
    }
}
