import QtQuick
import Panbooru

// Static copy of PbToolTip's look (popups do not render in a mockup).
Rectangle {
    property string text
    property string shortcut
    width: row.implicitWidth; height: row.implicitHeight
    radius: 8
    color: "#f2181b21"
    border.width: 1; border.color: Theme.popupBorder
    Row {
        id: row
        spacing: 8; leftPadding: 10; rightPadding: 10; topPadding: 5; bottomPadding: 5
        Text { text: parent.parent.text; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
        KeyCaps { shortcut: parent.parent.shortcut; anchors.verticalCenter: parent.verticalCenter }
    }
}
