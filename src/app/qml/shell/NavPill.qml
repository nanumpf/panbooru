import QtQuick
import Panbooru

// Back and forward in a pill of their own, at the same spot on every page (AppShell places it
// above the page, so it stays while a page's search row scrolls away). Page rows leave
// `Shell.navInset` free for it.
Rectangle {
    id: root

    readonly property int inset: 4

    width: Shell.navPillWidth
    height: 38
    radius: height / 2
    color: "#1d222b"
    border.width: 1
    border.color: Theme.toolbarBorder

    // Nothing under the pill reacts, not even through a dimmed button.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
    HoverHandler { blocking: true }

    Row {
        x: root.inset
        y: root.inset
        IconButton {
            objectName: "navBack"
            width: (root.width - 2 * root.inset) / 2
            height: root.height - 2 * root.inset
            cornerRadius: height / 2
            focusPolicy: Qt.TabFocus
            iconName: "left"
            label: qsTr("Back")
            shortcut: "Mod+["
            enabled: Shell.canGoBack
            onClicked: Shell.back()
        }
        IconButton {
            objectName: "navForward"
            width: (root.width - 2 * root.inset) / 2
            height: root.height - 2 * root.inset
            cornerRadius: height / 2
            focusPolicy: Qt.TabFocus
            iconName: "right"
            label: qsTr("Forward")
            shortcut: "Mod+]"
            enabled: Shell.canGoForward
            onClicked: Shell.forward()
        }
    }
}
