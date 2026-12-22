import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Single-line text input. `error` paints the border red; `leadingIcon` shows an icon at the left.
TextField {
    id: root

    property bool error: false
    property string leadingIcon: ""

    implicitHeight: Math.max(36, Theme.touchTarget)
    // The leading icon sits as far from the left as from the top and bottom.
    readonly property real iconInset: (height - 16) / 2
    leftPadding: leadingIcon.length > 0 ? iconInset + 16 + 8 : 12
    rightPadding: 12
    font.pixelSize: Theme.fontSize
    font.family: Theme.fontFamily
    color: Theme.text
    placeholderTextColor: Theme.textFaint
    selectionColor: "#664d6a96"
    selectedTextColor: Theme.text
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    hoverEnabled: true
    opacity: enabled ? 1 : 0.35

    background: Rectangle {
        radius: Theme.radiusField
        color: Theme.fieldBg
        border.width: 1
        border.color: root.error ? Theme.red : root.activeFocus ? Theme.focus
            : root.hovered ? "#46506a" : Theme.fieldBorder
        Icon {
            objectName: "fieldIcon"
            visible: root.leadingIcon.length > 0
            name: root.leadingIcon
            size: 16
            color: Theme.textMuted
            x: root.iconInset
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
