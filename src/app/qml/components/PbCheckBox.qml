import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Checkbox with an indeterminate state: set `tristate: true` and use checkState (Qt.PartiallyChecked).
CheckBox {
    id: root

    implicitHeight: Math.max(28, contentItem.implicitHeight + 8, Theme.touchTarget)
    spacing: 10
    padding: 4
    // The box sits as far from the left as from the top and bottom.
    leftPadding: Shell.compact ? 5 : (height - 18) / 2
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    font.pixelSize: Theme.fontSize
    font.family: Theme.fontFamily
    Accessible.name: text

    indicator: Rectangle {
        x: root.leftPadding
        y: (root.height - height) / 2
        width: 18
        height: 18
        radius: 5
        color: root.checkState === Qt.Unchecked ? Theme.fieldBg : Theme.accent
        border.width: 1
        border.color: root.checkState === Qt.Unchecked
            ? (root.hovered ? "#5a6680" : "#46506a") : Theme.accent

        Icon {
            anchors.centerIn: parent
            visible: root.checkState === Qt.Checked
            name: "check"
            size: 14
            color: Theme.primaryText
        }
        Rectangle {
            anchors.centerIn: parent
            visible: root.checkState === Qt.PartiallyChecked
            width: 8
            height: 2
            radius: 1
            color: Theme.primaryText
        }
        FocusRing { baseRadius: 5; shown: root.visualFocus }
    }

    contentItem: Text {
        textFormat: Text.PlainText
        text: root.text
        font: root.font
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        leftPadding: root.indicator.width + root.spacing
        elide: Text.ElideRight
        wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
    }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
