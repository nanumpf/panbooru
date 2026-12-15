import QtQuick
import Panbooru

// One destination in the sidebar's dock: an icon in an equal-width cell, the name and shortcut
// in a tooltip. Same row looks as NavRow (active, hover, drop target), on the dock's surface.
FocusScope {
    id: root

    property string label
    property string iconName
    property string shortcut
    property bool active: false
    property bool dropTarget: false
    readonly property bool hovered: hover.hovered
    readonly property color fillColor: dropTarget ? "#34465a" : active ? "#252a35" : hovered ? "#20232b" : "transparent"

    signal activated()
    signal middleClicked()

    implicitHeight: 30
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: label
    Accessible.description: shortcut
    Accessible.focusable: true
    Accessible.onPressAction: root.activated()
    Keys.onReturnPressed: root.activated()
    Keys.onEnterPressed: root.activated()
    Keys.onSpacePressed: root.activated()

    readonly property bool visualFocus: activeFocus && focusReason !== Qt.MouseFocusReason
    property int focusReason: Qt.OtherFocusReason
    onActiveFocusChanged: if (!activeFocus) focusReason = Qt.OtherFocusReason

    Rectangle {
        anchors.fill: parent
        radius: 7
        color: root.fillColor
        border.width: root.dropTarget ? 1 : 0
        border.color: "#90a9c5"
        FocusRing { shown: root.visualFocus; baseRadius: 7 }
    }
    Icon {
        anchors.centerIn: parent
        name: root.iconName
        size: 15
        color: root.active || root.hovered ? "#f1f1f7" : "#8f939e"
    }
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        cursorShape: Qt.PointingHandCursor
        onPressed: root.focusReason = Qt.MouseFocusReason
        onClicked: mouse => {
            if (mouse.button === Qt.MiddleButton) root.middleClicked();
            else root.activated();
        }
    }
    HoverHandler { id: hover }

    PbToolTip {
        text: root.label
        shortcut: root.shortcut
        visible: root.hovered
    }
}
