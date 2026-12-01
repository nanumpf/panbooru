import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Full-height sidebar: SidebarCrop's view list plus the album section and fixed destinations
// (copied from kit/MockSidebar). Children are overlays.
Item {
    id: root
    property alias rows: crop.rows
    property alias listY: crop.listY
    default property alias overlays: crop.overlays
    width: Theme.sidebarWidth
    height: 900
    SidebarCrop { id: crop; height: parent.height; fadeBottom: false }
    ColumnLayout {
        anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom
        anchors.leftMargin: 10; anchors.rightMargin: 11; anchors.bottomMargin: 12
        spacing: 0
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.bottomMargin: 14; color: "#282b33" }
        Text { Layout.leftMargin: 12; Layout.bottomMargin: 11; text: "ALBUMS"; color: "#6e7482"
               font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 1.6 }
        Column {
            Layout.fillWidth: true; Layout.bottomMargin: 10
            spacing: 2
            Repeater {
                model: [ { label: "Wallpapers", hue: 0.58 }, { label: "Sketches", hue: 0.08 } ]
                Item {
                    required property var modelData
                    width: parent.width - 4; height: 36
                    NavRow { anchors.fill: parent; label: modelData.label; iconName: "book-image" }
                    Tile { x: 10; anchors.verticalCenter: parent.verticalCenter; width: 25; height: 25; radius: 6
                           hue: modelData.hue; seed: 7 }
                }
            }
        }
        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: "#262932" }
        Item { Layout.preferredHeight: 10 }
        Repeater {
            model: [ { label: "Albums", icon: "book-image" }, { label: "Favorites", icon: "heart" },
                     { label: "Saved searches", icon: "saved" }, { label: "Settings", icon: "settings" } ]
            NavRow { required property var modelData; Layout.fillWidth: true
                     label: modelData.label; iconName: modelData.icon }
        }
    }
}
