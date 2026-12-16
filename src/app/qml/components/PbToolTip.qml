import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Tooltip with the action name and, when there is one, its shortcut as key caps. Never shows in
// the phone layout (there is no hover on touch; a press would flash it).
ToolTip {
    id: root
    property string shortcut

    delay: 550
    timeout: -1
    padding: 0
    margins: 8
    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.hoverMs }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Theme.hoverMs }
    }

    contentItem: Row {
        visible: !Shell.compact
        spacing: 8
        leftPadding: 10
        rightPadding: 10
        topPadding: 5
        bottomPadding: 5
        Text {
            textFormat: Text.PlainText
            text: root.text
            color: Theme.text
            font.pixelSize: 12
            font.family: Theme.fontFamily
            anchors.verticalCenter: parent.verticalCenter
        }
        KeyCaps {
            shortcut: root.shortcut
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    background: Rectangle {
        visible: !Shell.compact
        radius: 8
        color: "#f2181b21"
        border.width: 1
        border.color: Theme.popupBorder
    }
}
