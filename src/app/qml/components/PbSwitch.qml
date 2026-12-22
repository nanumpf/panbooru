import QtQuick
import QtQuick.Controls.Basic
import Panbooru

Switch {
    id: root

    property bool animated: true

    implicitHeight: Math.max(28, Theme.touchTarget)
    spacing: 10
    padding: 4
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    font.pixelSize: Theme.fontSize
    font.family: Theme.fontFamily
    Accessible.name: text

    indicator: Rectangle {
        x: root.leftPadding
        y: (root.height - height) / 2
        width: 36
        height: 20
        radius: 10
        color: root.checked ? Theme.accent : Theme.trackBg
        border.width: 1
        border.color: root.checked ? Theme.accent : "#46506a"

        Rectangle {
            x: root.checked ? parent.width - width - 3 : 3
            anchors.verticalCenter: parent.verticalCenter
            width: root.down ? 16 : 14
            height: 14
            radius: 7
            color: root.checked ? Theme.primaryText : Theme.text
            Behavior on x { enabled: root.animated; NumberAnimation { duration: Theme.hoverMs * 1.5; easing.type: Easing.OutCubic } }
            Behavior on width { enabled: root.animated; NumberAnimation { duration: Theme.hoverMs } }
        }
        FocusRing { baseRadius: 10; shown: root.visualFocus }
    }

    contentItem: Text {
        textFormat: Text.PlainText
        visible: root.text.length > 0
        text: root.text
        font: root.font
        color: Theme.text
        verticalAlignment: Text.AlignVCenter
        leftPadding: root.indicator.width + root.spacing
    }

    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
