import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Small action button of the task popover. quiet: no border, dimmer text.
Button {
    id: root
    property bool quiet: false
    implicitHeight: Math.max(24, Theme.touchTarget)
    leftPadding: 9
    rightPadding: 9
    hoverEnabled: true
    font.pixelSize: 11
    background: Rectangle {
        radius: 6
        color: root.hovered ? Theme.popupHover : root.quiet ? "transparent" : Theme.taskButtonBg
        border.width: root.quiet ? 0 : 1
        border.color: Theme.taskButtonBorder
        FocusRing { shown: root.visualFocus; baseRadius: 6 }
    }
    contentItem: Text {
        textFormat: Text.PlainText
        text: root.text
        font: root.font
        color: root.quiet ? (root.hovered ? Theme.text : Theme.taskTextSoft) : Theme.taskText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
