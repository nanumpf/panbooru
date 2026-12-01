import QtQuick
import QtQuick.Layouts
import Panbooru

// A radio-like card: title + size on top, two lines of explanation.
Rectangle {
    id: root
    property string title
    property string size
    property string text
    property string badge: ""
    property bool on: false
    implicitHeight: col.implicitHeight + 28
    radius: 12
    color: on ? "#14bcc9e4" : "transparent"
    border.width: 1
    border.color: on ? "#7f97bd" : Theme.fieldBorder
    ColumnLayout {
        id: col
        x: 14; y: 14; width: parent.width - 28
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            spacing: 9
            Rectangle {
                width: 16; height: 16; radius: 8
                color: root.on ? Theme.accent : "transparent"
                border.width: root.on ? 0 : 1; border.color: "#46506a"
                Rectangle { visible: root.on; anchors.centerIn: parent; width: 6; height: 6; radius: 3; color: Theme.primaryText }
            }
            Text { text: root.title; color: Theme.text; font.pixelSize: 14; font.weight: Font.Medium; font.family: Theme.fontFamily }
            Text { visible: root.badge !== ""; text: root.badge; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
            Item { Layout.fillWidth: true }
            Text { text: root.size; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
                   font.features: { "tnum": 1 } }
        }
        Text { Layout.fillWidth: true; Layout.leftMargin: 25; text: root.text; wrapMode: Text.Wrap
               color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily; lineHeight: 1.15 }
    }
}
