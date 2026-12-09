import QtQuick
import QtQuick.Layouts
import Panbooru

// Static copy of sidebar/Sidebar.qml's look (brand, workspace chip, New search, views,
// ALBUMS, fixed destinations) built from the real NavRow. No controllers.
//   views:  [{label, icon?, color?, active?}]   albums: [{label, hue, temporary?, active?}]
Item {
    id: root
    property var views: [
        { label: "kantoku", icon: "artist", color: Theme.red, active: true },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    property var albums: [ { label: "Wallpapers", hue: 0.58 }, { label: "Sketches", hue: 0.08 } ]
    property string page: ""          // "albums" | "favorites" | "saved" | "settings"
    property string workspace: "Main"
    property Item extra: null         // optional item placed above the destinations
    default property alias belowViews: slot.data
    width: Theme.sidebarWidth

    Rectangle {
        anchors.fill: parent
        color: "#101115"
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#22242b" }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.sidebarInset; anchors.rightMargin: 11; anchors.bottomMargin: 12
        spacing: 0
        Item {
            Layout.fillWidth: true; Layout.preferredHeight: 48
            Row {
                anchors.left: parent.left; anchors.leftMargin: Theme.navIconX + 3; anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.navTextX - Theme.navIconX - 3 - 24
                Rectangle { width: 24; height: 24; radius: 7; color: "transparent"; border.width: 1; border.color: "#575c69" }
                Text { text: "Panbooru"; color: Theme.text; font.pixelSize: 17; font.weight: Font.DemiBold; font.letterSpacing: -0.5 }
            }
            Rectangle {
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                width: chip.implicitWidth; height: 28; radius: 8; color: "#1b1d24"
                Row { id: chip; anchors.verticalCenter: parent.verticalCenter; leftPadding: 9; rightPadding: 7; spacing: 6
                    Text { text: root.workspace; color: Theme.textMuted; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                    Icon { name: "log-out"; size: 14; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter } }
            }
        }
        Rectangle {
            Layout.fillWidth: true; Layout.preferredHeight: 40; Layout.bottomMargin: 16
            radius: 9; color: "#1b1d24"
            Row { anchors.left: parent.left; anchors.leftMargin: Theme.navIconX + 6; anchors.verticalCenter: parent.verticalCenter; spacing: Theme.navTextX - Theme.navIconX - 6 - 18
                Icon { name: "plus"; size: 18; color: "#a5a9b4" }
                Text { text: "New search"; color: "#a5a9b4"; font.pixelSize: Theme.fontSize; anchors.verticalCenter: parent.verticalCenter } }
        }
        Column {
            Layout.fillWidth: true
            spacing: 2
            Repeater {
                model: root.views
                NavRow {
                    required property var modelData
                    width: parent.width - 4
                    label: modelData.label
                    iconName: modelData.icon || "search"
                    active: !!modelData.active
                    iconColor: modelData.color ? modelData.color : (active ? "#f1f1f7" : "#a5a9b4")
                }
            }
        }
        Item { id: slot; Layout.fillWidth: true; Layout.preferredHeight: childrenRect.height }
        Item { Layout.fillHeight: true }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.bottomMargin: 14; color: "#282b33" }
        Text { Layout.leftMargin: Theme.navIconX; Layout.bottomMargin: 11; text: "ALBUMS"; color: "#6e7482"
               font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 1.6 }
        Column {
            Layout.fillWidth: true; Layout.bottomMargin: 10
            spacing: 4
            Repeater {
                model: root.albums
                // Static copy of sidebar/AlbumBanner.qml with placeholder art as the cover.
                Item {
                    required property var modelData
                    width: parent.width - 4; height: 42
                    readonly property var scrim: modelData.active ? [0.90, 0.40, 0.06] : [0.90, 0.60, 0.25]
                    SquircleMask {
                        anchors.fill: parent; radius: 9
                        Art { anchors.fill: parent; hue: modelData.hue; seed: 7; light: 0.5 }
                    }
                    Rectangle {
                        anchors.fill: parent; radius: 9
                        gradient: Gradient { orientation: Gradient.Horizontal
                            GradientStop { position: 0.0; color: Qt.rgba(0.063, 0.067, 0.082, scrim[0]) }
                            GradientStop { position: 0.55; color: Qt.rgba(0.063, 0.067, 0.082, scrim[1]) }
                            GradientStop { position: 1.0; color: Qt.rgba(0.063, 0.067, 0.082, scrim[2]) } }
                    }
                    Rectangle { anchors.fill: parent; radius: 9; color: "transparent"
                                border.width: modelData.active ? 1 : 0; border.color: "#c4d0e4" }
                    Text { x: Theme.navTextX; width: parent.width - x - 10; anchors.verticalCenter: parent.verticalCenter
                           text: modelData.label; elide: Text.ElideRight; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
                           color: modelData.active ? "#ffffff" : "#d6d9e0"; font.weight: modelData.active ? Font.DemiBold : Font.Normal }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: "#262932" }
        Item { Layout.preferredHeight: 10 }
        Repeater {
            model: [ { page: "albums", label: "Albums", icon: "book-image" },
                     { page: "favorites", label: "Favorites", icon: "heart" },
                     { page: "saved", label: "Saved searches", icon: "saved" },
                     { page: "settings", label: "Settings", icon: "settings" } ]
            NavRow {
                required property var modelData
                Layout.fillWidth: true
                label: modelData.label; iconName: modelData.icon
                active: root.page === modelData.page
            }
        }
    }
}
