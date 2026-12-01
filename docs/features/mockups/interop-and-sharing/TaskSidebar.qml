import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Kit MockSidebar plus the task bar at the bottom (sidebar/TaskBar.qml look).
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
    property string taskCaption: ""
    property real taskPercent: 0
    property bool taskOpen: false
    default property alias belowViews: slot.data
    width: Theme.sidebarWidth

    Rectangle {
        anchors.fill: parent
        color: "#101115"
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#22242b" }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: 10; anchors.rightMargin: 11; anchors.bottomMargin: 12
        spacing: 0
        Item {
            Layout.fillWidth: true; Layout.preferredHeight: 48
            Row {
                anchors.left: parent.left; anchors.leftMargin: 9; anchors.verticalCenter: parent.verticalCenter
                spacing: 12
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
            Row { anchors.left: parent.left; anchors.leftMargin: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 10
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
        Text { Layout.leftMargin: 12; Layout.bottomMargin: 11; text: "ALBUMS"; color: "#6e7482"
               font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 1.6 }
        Column {
            Layout.fillWidth: true; Layout.bottomMargin: 10
            spacing: 2
            Repeater {
                model: root.albums
                Item {
                    required property var modelData
                    width: parent.width - 4; height: 36
                    NavRow { anchors.fill: parent; label: modelData.label; active: !!modelData.active
                             kind: modelData.temporary ? "temporary" : "" ; iconName: "book-image" }
                    Tile { x: 10; anchors.verticalCenter: parent.verticalCenter; width: 25; height: 25; radius: 6
                           hue: modelData.hue; seed: 7 }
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
        Item {
            visible: root.taskCaption !== ""
            Layout.fillWidth: true; Layout.preferredHeight: 38
            TaskMeter { x: 5; y: 10; width: parent.width - 10; percent: root.taskPercent }
            Text { x: 5; y: 20; width: parent.width - 10; text: root.taskCaption; elide: Text.ElideRight
                   color: root.taskOpen ? "#d5dae4" : "#a5a9b4"; font.pixelSize: 11; font.features: { "tnum": 1 } }
        }
    }
}
