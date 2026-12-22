import QtQuick
import QtQuick.Layouts
import Panbooru

// One toast: icon, message, optional action button. Used by Toaster.
PopupSurface {
    id: root

    required property string tid
    required property string message
    required property string tone
    required property string actionLabel

    readonly property color accent: tone === "info" ? Theme.toastInfoAccent : Theme.toastSuccessAccent
    readonly property bool hot: hover.hovered || actionArea.activeFocus

    radius: Math.min(height / 2, 18)
    color: tone === "info" ? Theme.toastInfoBg : Theme.toastSuccessBg
    border.color: tone === "info" ? Theme.toastInfoBorder : Theme.toastSuccessBorder
    shadowStrength: 0.5
    // Phone layout: no wider than this, a long message wraps.
    property real maxWidth: Infinity
    width: Math.min(implicitWidth, maxWidth)
    implicitHeight: Shell.compact ? Math.max(36, messageText.implicitHeight + 20) : 36
    // The icon sits as far from the left as from the top and bottom, and so does the action
    // button from the right (of a one-line toast, 36 high); a message without an action ends 12 from the edge.
    readonly property real iconInset: (36 - 16) / 2
    readonly property real actionInset: (36 - 26) / 2
    readonly property real endInset: actionLabel.length > 0 ? actionInset : 12
    implicitWidth: row.implicitWidth + iconInset + endInset

    Accessible.role: Accessible.AlertMessage
    Accessible.name: message

    HoverHandler { id: hover }
    onHotChanged: hot ? Toasts.pause(tid) : Toasts.resume(tid)

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.leftMargin: root.iconInset
        anchors.rightMargin: root.endInset
        spacing: 8

        Icon { objectName: "toastIcon"; name: "check"; size: 16; color: root.accent }
        Text {
            id: messageText
            textFormat: Text.PlainText
            wrapMode: Shell.compact ? Text.Wrap : Text.NoWrap
            text: root.message
            color: "#e8ecf4"
            font.pixelSize: 13
            font.family: Theme.fontFamily
            Layout.fillWidth: true
        }
        Rectangle {
            id: actionButton
            objectName: "toastAction"
            visible: root.actionLabel.length > 0
            implicitWidth: actionText.implicitWidth + 22
            implicitHeight: 26
            radius: 13
            color: actionArea.containsMouse ? Qt.alpha(root.accent, 0.27) : Qt.alpha(root.accent, 0.16)
            Text {
                id: actionText
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: root.actionLabel
                color: root.accent
                font.pixelSize: 13
                font.weight: Font.DemiBold
                font.family: Theme.fontFamily
            }
            Accessible.role: Accessible.Button
            Accessible.name: root.actionLabel
            Accessible.onPressAction: Toasts.runAction(root.tid)
            MouseArea {
                id: actionArea
                anchors.fill: parent
                anchors.margins: -Math.max(0, (Theme.touchTarget - 26) / 2)
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                activeFocusOnTab: true
                Keys.onReturnPressed: Toasts.runAction(root.tid)
                Keys.onSpacePressed: Toasts.runAction(root.tid)
                onClicked: Toasts.runAction(root.tid)
            }
        }
    }
}
