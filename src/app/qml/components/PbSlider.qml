import QtQuick
import QtQuick.Controls.Basic
import Panbooru

Slider {
    id: root

    implicitWidth: 180
    implicitHeight: Math.max(24, Theme.touchTarget)
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    Accessible.name: "Slider"

    background: Rectangle {
        x: root.leftPadding
        y: root.topPadding + root.availableHeight / 2 - height / 2
        width: root.availableWidth
        height: 4
        radius: 2
        color: Theme.trackBg

        Rectangle {
            width: root.visualPosition * parent.width
            height: parent.height
            radius: 2
            color: Theme.accent
        }
    }

    handle: Rectangle {
        x: root.leftPadding + root.visualPosition * (root.availableWidth - width)
        y: root.topPadding + root.availableHeight / 2 - height / 2
        width: 16
        height: 16
        radius: 8
        color: root.pressed ? Theme.primaryHover : Theme.primaryBg
        border.width: root.hovered || root.pressed ? 3 : 0
        border.color: "#33bcc9e4"
        FocusRing { baseRadius: 8; shown: root.visualFocus }
    }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
