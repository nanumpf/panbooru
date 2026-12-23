import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Icon-only button. `label` is required: it is the accessible name and the tooltip text.
// `active` (or `checked` with checkable) shows the toggled-on look. tone: "default" | "danger" | "accent".
Button {
    id: root

    required property string iconName
    required property string label
    property string shortcut
    property int iconSize: Theme.iconSize
    property color iconColor: tone === "danger" ? Theme.danger : tone === "accent" ? Theme.red : Theme.text
    property string tone: "default"
    property bool active: false
    property bool showTooltip: true
    property real cornerRadius: Shell.compact ? Math.min(width, height, Theme.touchFill) / 2 : Theme.radiusControl
    property color hoverFill: Theme.iconHover

    // Phone layout: at least the touch target (48).
    implicitWidth: Math.max(Theme.iconButtonSize, Theme.touchTarget)
    implicitHeight: Math.max(Theme.iconButtonSize, Theme.touchTarget)
    padding: 0
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35
    Accessible.name: label
    Accessible.description: shortcut

    // Phone layout: drawn as a 40 px circle in the middle of the touch size.
    topInset: Shell.compact ? Math.max(0, (height - Theme.touchFill) / 2) : 0
    bottomInset: topInset
    leftInset: Shell.compact ? Math.max(0, (width - Theme.touchFill) / 2) : 0
    rightInset: leftInset

    background: Rectangle {
        radius: root.cornerRadius
        color: root.down ? Theme.buttonPressed
            : (root.active || root.checked) ? Theme.popupActive
            : root.hovered ? root.hoverFill : "transparent"
        FocusRing { baseRadius: root.cornerRadius; shown: root.visualFocus }
    }

    contentItem: Item {
        Icon {
            anchors.centerIn: parent
            name: root.iconName
            size: root.iconSize
            color: root.iconColor
        }
    }

    PbToolTip {
        text: root.label
        shortcut: root.shortcut
        visible: root.showTooltip && root.hovered && !root.down
    }

    HoverHandler { cursorShape: root.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
}
