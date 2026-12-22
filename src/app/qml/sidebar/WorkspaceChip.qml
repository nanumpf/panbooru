import QtQuick
import Panbooru

// The sidebar header's workspace chip: optional safe-mode shield, the workspace name and a
// log-out icon. Both icons are 14 px, 7 from the chip's edge, top and bottom; without the
// shield the name starts 9 from the left. `room` is the widest the chip may get (the name
// elides to fit).
Rectangle {
    id: root

    property string name
    property bool safe: false
    property real room: 200

    signal activated()

    width: chipRow.implicitWidth
    height: 28
    radius: 8
    color: hover.hovered ? "#22252d" : "#1b1d24"
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: qsTr("Close workspace “%1”").arg(root.name)
    Accessible.description: root.safe ? qsTr("Safe workspace") : ""
    Accessible.onPressAction: root.activated()
    Keys.onReturnPressed: root.activated()
    Keys.onSpacePressed: root.activated()

    readonly property real iconInset: (height - 14) / 2

    Row {
        id: chipRow
        anchors.verticalCenter: parent.verticalCenter
        leftPadding: root.safe ? root.iconInset : 9
        rightPadding: root.iconInset
        spacing: 6
        Icon {
            objectName: "chipShield"
            visible: root.safe
            name: "rating"
            size: 14
            color: Theme.green
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            textFormat: Text.PlainText
            objectName: "chipName"
            width: Math.max(0, Math.min(implicitWidth, root.room - chipRow.leftPadding
                            - chipRow.rightPadding - chipRow.spacing - 14
                            - (root.safe ? 14 + chipRow.spacing : 0)))
            text: root.name
            color: Theme.textMuted
            font.pixelSize: 12
            elide: Text.ElideRight
            anchors.verticalCenter: parent.verticalCenter
        }
        Icon {
            objectName: "chipLeave"
            name: "log-out"
            size: 14
            color: hover.hovered ? Theme.text : Theme.textMuted
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    FocusRing { shown: root.activeFocus; baseRadius: 8 }
    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler {
        margin: Math.max(0, (Theme.touchTarget - root.height) / 2)
        onTapped: root.activated()
    }
    PbToolTip {
        visible: hover.hovered
        text: root.safe ? qsTr("Close safe workspace") : qsTr("Close workspace")
    }
}
