import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Small action button of the task popover. quiet: no border, dimmer text.
Button {
    id: root
    property bool quiet: false
    implicitHeight: 24
    leftPadding: 9
    rightPadding: 9
    hoverEnabled: true
    font.pixelSize: 11
    background: Rectangle {
        radius: 6
        color: root.hovered ? "#303848" : root.quiet ? "transparent" : "#262c37"
        border.width: root.quiet ? 0 : 1
        border.color: "#3a4252"
        FocusRing { shown: root.visualFocus; baseRadius: 6 }
    }
    contentItem: Text {
        text: root.text
        font: root.font
        color: root.quiet ? (root.hovered ? "#e6e9ef" : "#a5a9b4") : "#d5dae4"
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
