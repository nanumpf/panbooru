import QtQuick
import Panbooru

// One destination in the sidebar's dock: an icon in an equal-width cell, with `shortLabel` beside (phone layout: under)
// it when the sidebar decides there is room (`showLabel`); the full name and shortcut in a tooltip. Same row looks as NavRow (active, hover, drop target), on the dock's surface.
FocusScope {
    id: root

    property string label
    property string iconName
    property string shortLabel: label
    property bool showLabel: false
    property string shortcut
    property bool active: false
    property bool dropTarget: false
    readonly property bool hovered: hover.hovered
    readonly property color fillColor: dropTarget ? "#34465a" : active ? "#2a2f3b" : hovered ? "#22252d" : "transparent"

    signal activated()
    signal middleClicked()

    // Phone layout: a larger icon with its label under it.
    readonly property bool stacked: Shell.compact
    implicitHeight: stacked ? 54 : 30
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
    Grid {
        anchors.centerIn: parent
        columns: root.stacked ? 1 : 2
        spacing: root.stacked ? 4 : 5
        horizontalItemAlignment: Grid.AlignHCenter
        verticalItemAlignment: Grid.AlignVCenter
        Icon {
            objectName: "dockIcon"
            name: root.iconName
            size: root.stacked ? 22 : 15
            color: root.active || root.hovered ? "#f1f1f7" : "#8f939e"
        }
        Text {
            textFormat: Text.PlainText
            objectName: "dockLabel"
            visible: root.showLabel
            text: root.shortLabel
            color: root.active || root.hovered ? "#f1f1f7" : "#a5a9b4"
            font.pixelSize: root.stacked ? 12 : 11   // Sidebar.dockFont measures this
            font.family: Theme.fontFamily
        }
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
