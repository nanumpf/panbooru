import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Static copy of pages/SettingsPage.qml's frame: header with title and search, sticky section
// nav with the sliding highlight, and a 720 px content column. Children go in the column.
AppFrame {
    id: root
    sidebar.page: "settings"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]
    property var sections: ["Appearance", "Gallery", "Viewer", "Playback", "Downloads", "Workspaces", "Backup", "Keyboard shortcuts", "Gelbooru connection"]
    property string active: "Gallery"
    property real scrollY: 0
    default property alias body: col.data

    Item {
        id: header
        width: parent.width; height: 68
        Text { x: 32; anchors.verticalCenter: parent.verticalCenter; text: "Settings"; color: Theme.text; font.pixelSize: 22; font.weight: Font.DemiBold }
        PbTextField { anchors.right: parent.right; anchors.rightMargin: 32; anchors.verticalCenter: parent.verticalCenter; width: 260; leadingIcon: "search"; placeholderText: "Search settings" }
    }
    Item {
        x: 24; y: 68; width: 180
        Rectangle { width: parent.width; height: 32; radius: 8; color: "#252a35"; y: 32 * Math.max(0, root.sections.indexOf(root.active)) }
        Column {
            width: parent.width
            Repeater {
                model: root.sections
                Item {
                    required property string modelData
                    width: 180; height: 32
                    Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: modelData; font.pixelSize: Theme.fontSize
                           color: root.active === modelData ? "#f1f1f7" : "#a5a9b4" }
                }
            }
        }
    }
    Item {
        x: 24 + 180 + 28; y: 68
        width: parent.width - x - 24; height: parent.height - 68
        clip: true
        Column {
            id: col
            y: -root.scrollY
            width: Math.min(parent.width, 720)
            spacing: 14
        }
    }
}
