import QtQuick
import Panbooru

// ☰ at the left of a page's first row in the compact (phone) layout: opens the sidebar drawer.
// Hidden (and taking no room in a layout) at desktop widths.
IconButton {
    iconName: "menu"
    label: qsTr("Menu")
    visible: Shell.compact
    implicitWidth: Math.max(Theme.iconButtonSize, Theme.touchTarget)
    implicitHeight: Math.max(Theme.iconButtonSize, Theme.touchTarget)
    onClicked: Shell.openDrawer()
}
