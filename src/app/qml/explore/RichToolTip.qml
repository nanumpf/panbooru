import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// A tooltip of several styled lines (`text` is StyledText): what the blacklist leaves out.
ToolTip {
    id: root

    delay: 550
    timeout: -1
    padding: 0
    margins: 8
    contentItem: Text {
        leftPadding: 12; rightPadding: 12; topPadding: 8; bottomPadding: 8
        text: root.text
        textFormat: Text.StyledText
        color: Theme.text
        lineHeight: 1.25
        font.pixelSize: 12
        font.family: Theme.fontFamily
    }
    background: Rectangle {
        radius: 8
        color: "#f2181b21"
        border.width: 1
        border.color: Theme.popupBorder
    }
}
