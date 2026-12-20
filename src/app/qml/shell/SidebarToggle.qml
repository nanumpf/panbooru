import QtQuick
import Panbooru

// Hides and shows the sidebar: a round button left of the back / forward pill, in its style.
// Not in the compact layout, where ☰ (MenuButton) opens the sidebar.
Rectangle {
    id: root

    width: 38
    height: 38
    radius: height / 2
    color: "#1d222b"
    border.width: 1
    border.color: Theme.toolbarBorder

    // Nothing under it reacts, not even at its rim.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
    HoverHandler { blocking: true }

    IconButton {
        objectName: "sidebarToggle"
        anchors.fill: parent
        anchors.margins: 4
        cornerRadius: height / 2
        focusPolicy: Qt.TabFocus
        iconName: "panel-left"
        label: Shell.sidebarVisible ? qsTr("Hide sidebar") : qsTr("Show sidebar")
        shortcut: "Mod+\\"
        onClicked: Shell.toggleSidebar()
    }
}
