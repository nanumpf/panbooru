import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Small action button of the task popover. quiet: no border, dimmer text.
Button {
    id: root
    property bool quiet: false
    implicitHeight: Math.max(24, Theme.touchTarget)
    leftPadding: Shell.compact ? 14 : 9
    rightPadding: leftPadding
    hoverEnabled: true
    font.pixelSize: 11
    // Phone layout: a pill in the touch height, as PbButton.
    topInset: Shell.compact ? Math.max(0, (height - 32) / 2) : 0
    bottomInset: topInset

    background: Rectangle {
        radius: Shell.compact ? height / 2 : 6
        color: root.hovered ? Theme.popupHover : root.quiet ? "transparent" : Theme.taskButtonBg
        border.width: root.quiet ? 0 : 1
        border.color: Theme.taskButtonBorder
        FocusRing { shown: root.visualFocus; baseRadius: parent.radius }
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
