import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Text button. variant: "plain" (default), "primary", "danger", "quiet".
Button {
    id: root

    property string variant: "plain"
    property string iconName: ""
    property bool hoverShown: true       // fills under the pointer

    readonly property color fg: variant === "primary" ? Theme.primaryText
        : variant === "danger" ? Theme.danger : Theme.text

    implicitHeight: Math.max(Theme.controlHeight, Theme.touchTarget)
    implicitWidth: Math.max(implicitHeight, contentItem.implicitWidth + leftPadding + rightPadding)
    // A leading icon sits as far from the left as from the top and bottom; text keeps 16. In the
    // phone layout only the height grows, not the icon's place beside a text.
    readonly property bool hasIcon: iconName.length > 0
    leftPadding: !hasIcon ? 16
        : ((Shell.compact && text.length > 0 ? Math.min(height, Theme.controlHeight) : height) - 16) / 2
    rightPadding: hasIcon && text.length === 0 ? leftPadding : 16
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    font.pixelSize: Theme.fontSize
    font.family: Theme.fontFamily
    Accessible.name: text

    // Phone layout: a 40 px pill in the middle of the touch height.
    topInset: Shell.compact ? Math.max(0, (height - Theme.touchFill) / 2) : 0
    bottomInset: topInset

    background: Rectangle {
        radius: Shell.compact ? height / 2 : Theme.radiusControl
        color: {
            const down = root.down, hov = root.hovered && root.hoverShown;
            switch (root.variant) {
            case "primary": return hov || down ? Theme.primaryHover : Theme.primaryBg;
            case "danger": return down ? Theme.dangerBg : hov ? Theme.dangerHover : Theme.dangerBg;
            case "quiet": return down ? Theme.buttonPressed : hov ? Theme.popupHover : "transparent";
            default: return down ? Theme.buttonPressed : hov ? Theme.buttonHover : Theme.buttonBg;
            }
        }
        FocusRing { baseRadius: parent.radius; shown: root.visualFocus }
    }

    // In the middle, also of a button that is wider than its text.
    contentItem: Item {
        implicitWidth: label.implicitWidth
        implicitHeight: label.implicitHeight
        Row {
            id: label
            anchors.centerIn: parent
            spacing: 8
            Icon {
                objectName: "buttonIcon"
                visible: root.hasIcon
                name: root.iconName
                size: 16
                color: root.fg
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                textFormat: Text.PlainText
                visible: root.text.length > 0
                text: root.text
                font: root.font
                color: root.fg
                elide: Text.ElideRight
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }

    HoverHandler { cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
