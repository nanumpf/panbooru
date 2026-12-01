import QtQuick
import Panbooru

// Static copy of PbToolTip's look. `rich` is StyledText.
Rectangle {
    id: root
    property string rich: ""
    property string shortcut: ""
    radius: 8
    color: "#f2181b21"
    border.width: 1
    border.color: Theme.popupBorder
    width: row.implicitWidth
    height: row.implicitHeight
    Row {
        id: row
        spacing: 8
        leftPadding: 10; rightPadding: 10; topPadding: 5; bottomPadding: 5
        Text {
            text: root.rich
            textFormat: Text.StyledText
            color: Theme.text
            font.pixelSize: 12
            font.family: Theme.fontFamily
            anchors.verticalCenter: parent.verticalCenter
        }
        KeyCaps { shortcut: root.shortcut; anchors.verticalCenter: parent.verticalCenter }
    }
}
