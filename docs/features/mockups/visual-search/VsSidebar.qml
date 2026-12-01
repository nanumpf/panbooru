import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Variant of kit/MockSidebar.qml for visual search: a view row may carry a seed-image cover
// (`thumbHue`) and the task strip can show at the bottom (`task`).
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
    property var task: null           // {percent, caption, indeterminate, tone}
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
                Item {
                    required property var modelData
                    width: parent.width - 4; height: 33
                    NavRow {
                        anchors.fill: parent
                        label: modelData.label
                        iconName: modelData.icon || "search"
                        active: !!modelData.active
                        iconColor: modelData.thumbHue !== undefined ? "transparent"
                                   : modelData.color ? modelData.color : (active ? "#f1f1f7" : "#a5a9b4")
                    }
                    Tile { visible: modelData.thumbHue !== undefined; x: 10; anchors.verticalCenter: parent.verticalCenter
                           width: 20; height: 20; radius: 6; hue: modelData.thumbHue || 0; seed: modelData.thumbSeed || 3 }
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
            visible: root.task !== null
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            Item {
                x: 5; y: 10; width: parent.width - 10; height: 24
                TaskMeter {
                    width: parent.width
                    percent: root.task ? root.task.percent : 0
                    indeterminate: root.task ? !!root.task.indeterminate : false
                    tone: root.task && root.task.tone ? root.task.tone : "running"
                }
                Text {
                    y: 10; width: parent.width
                    text: root.task ? root.task.caption : ""
                    color: "#a5a9b4"; font.pixelSize: 11; font.features: { "tnum": 1 }
                    elide: Text.ElideRight
                }
            }
        }
    }
}
