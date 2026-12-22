import QtQuick
import Panbooru

// Opens the sidebar drawer where the navigation pill, which has the sidebar toggle, is not shown:
// at the left of a page's first row on phones and in windows under 480 px. Hidden (and taking no
// room in a layout) otherwise.
IconButton {
    iconName: "panel-left"
    label: qsTr("Show sidebar")
    visible: Shell.compact && !Shell.navPill
    onClicked: Shell.openDrawer()
}
