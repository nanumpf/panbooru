import QtQuick
import Panbooru

// The sidebar's New search button: as tall as a row's highlight (touch size in the
// phone layout), its icon on the sidebar grid
// (Theme.nav*) with the same 8 px on the left, top and bottom as every row icon.
Rectangle {
    id: root

    signal activated()

    readonly property Item iconItem: icon
    readonly property Item labelItem: label

    height: Math.max(31, Theme.touchTarget)
    radius: 8
    color: hover.hovered ? "#22252d" : "#1b1d24"
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.onPressAction: root.activated()
    Accessible.name: qsTr("New search")
    Keys.onReturnPressed: root.activated()
    Keys.onSpacePressed: root.activated()

    Icon {
        id: icon
        x: Theme.navIconX + (Theme.navIconSlot - size) / 2
        anchors.verticalCenter: parent.verticalCenter
        name: "plus"
        size: 15
        color: "#a5a9b4"
    }
    Text {
        id: label
        x: Theme.navTextX
        anchors.verticalCenter: parent.verticalCenter
        text: qsTr("New search")
        color: "#a5a9b4"
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
    }
    FocusRing { shown: root.activeFocus; baseRadius: root.radius }
    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    TapHandler { onTapped: root.activated() }
}
