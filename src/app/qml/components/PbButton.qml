import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Text button. variant: "plain" (default), "primary", "danger", "quiet".
Button {
    id: root

    property string variant: "plain"
    property string iconName: ""

    readonly property color fg: variant === "primary" ? Theme.primaryText
        : variant === "danger" ? Theme.danger : Theme.text

    implicitHeight: Theme.controlHeight
    implicitWidth: Math.max(implicitHeight, contentItem.implicitWidth + leftPadding + rightPadding)
    leftPadding: 16
    rightPadding: 16
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    font.pixelSize: Theme.fontSize
    font.family: Theme.fontFamily
    Accessible.name: text

    background: Rectangle {
        radius: Theme.radiusControl
        color: {
            const down = root.down, hov = root.hovered;
            switch (root.variant) {
            case "primary": return hov || down ? Theme.primaryHover : Theme.primaryBg;
            case "danger": return down ? Theme.dangerBg : hov ? Theme.dangerHover : Theme.dangerBg;
            case "quiet": return down ? Theme.buttonPressed : hov ? Theme.popupHover : "transparent";
            default: return down ? Theme.buttonPressed : hov ? Theme.buttonHover : Theme.buttonBg;
            }
        }
        Behavior on color { ColorAnimation { duration: Theme.hoverMs } }
        FocusRing { shown: root.visualFocus }
    }

    contentItem: Row {
        spacing: 8
        Icon {
            visible: root.iconName.length > 0
            name: root.iconName
            size: 16
            color: root.fg
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            visible: root.text.length > 0
            text: root.text
            font: root.font
            color: root.fg
            elide: Text.ElideRight
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    HoverHandler { cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
