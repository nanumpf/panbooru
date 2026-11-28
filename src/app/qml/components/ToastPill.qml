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

    radius: height / 2
    color: tone === "info" ? Theme.toastInfoBg : Theme.toastSuccessBg
    border.color: tone === "info" ? Theme.toastInfoBorder : Theme.toastSuccessBorder
    shadowStrength: 0.5
    implicitHeight: 36
    implicitWidth: row.implicitWidth + 12 + (actionLabel.length > 0 ? 6 : 12)

    Accessible.role: Accessible.AlertMessage
    Accessible.name: message

    HoverHandler { id: hover }
    onHotChanged: hot ? Toasts.pause(tid) : Toasts.resume(tid)

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: root.actionLabel.length > 0 ? 6 : 12
        spacing: 8

        Icon { name: "check"; size: 16; color: root.accent }
        Text {
            text: root.message
            color: "#e8ecf4"
            font.pixelSize: 13
            font.family: Theme.fontFamily
            Layout.fillWidth: true
        }
        Rectangle {
            id: actionButton
            visible: root.actionLabel.length > 0
            implicitWidth: actionText.implicitWidth + 22
            implicitHeight: 26
            radius: 13
            color: actionArea.containsMouse ? Qt.alpha(root.accent, 0.27) : Qt.alpha(root.accent, 0.16)
            Text {
                id: actionText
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
