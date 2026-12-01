import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// After "Add album": the album exists at once and fills as posts arrive; progress is a normal
// collection import in the sidebar task bar (popover open).
Rectangle {
    width: 1440; height: 900
    color: Theme.background

    TaskSidebar {
        id: side
        height: parent.height
        page: "albums"
        views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]
        albums: [ { label: "Wallpapers", hue: 0.58 }, { label: "Sketches", hue: 0.08 }, { label: "Wallpapers (2)", hue: 0.62 } ]
        taskCaption: "Adding to Wallpapers (2) · 64 of 128"
        taskPercent: 50
        taskOpen: true
    }

    Item {
        x: side.width; width: parent.width - x; height: parent.height
        ColumnLayout {
            anchors.fill: parent; anchors.leftMargin: 26; anchors.rightMargin: 26; anchors.topMargin: 20
            spacing: 14
            Text { text: "Albums"; color: Theme.text; font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily }
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 38
                spacing: 8
                PbTextField { Layout.fillWidth: true; Layout.maximumWidth: 460; implicitHeight: 38; placeholderText: "Search albums…"; leadingIcon: "search" }
                IconButton { iconName: "sort"; label: "Sort albums" }
                Item { Layout.fillWidth: true }
                PbButton { text: "Import…"; variant: "quiet"; iconName: "download" }
                PbButton { text: "Create album"; iconName: "plus" }
            }
            Grid {
                columns: 6
                Repeater {
                    model: [ { t: "Wallpapers", s: "128 items", h: [0.58, 0.08, 0.9, 0.35] },
                             { t: "Sketches", s: "64 items", h: [0.08, 0.12, 0.02, 0.15] },
                             { t: "Wallpapers (2)", s: "64 of 128 added", h: [0.62, 0.55, 0.7, 0.5], fresh: true } ]
                    Item {
                        required property var modelData
                        width: 194; height: 286
                        Fan { anchors.horizontalCenter: parent.horizontalCenter; y: 23; hues: modelData.h }
                        Column {
                            y: 23 + 180 + 12; width: parent.width; spacing: 4
                            Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.t; color: Theme.text
                                   font.pixelSize: 14; font.weight: Font.Medium; font.family: Theme.fontFamily }
                            Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData.s; color: Theme.textFaint
                                   font.pixelSize: 11; font.family: Theme.fontFamily; font.features: { "tnum": 1 } }
                        }
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }

    // Task popover above the task bar
    PopupSurface {
        x: 14; y: 900 - 52 - height
        width: 332; height: list.implicitHeight + 12
        ColumnLayout {
            id: list
            x: 6; y: 6; width: parent.width - 12
            spacing: 4
            RowLayout {
                Layout.fillWidth: true; Layout.leftMargin: 6; Layout.bottomMargin: 2; Layout.minimumHeight: 24
                Text { Layout.fillWidth: true; text: "Background tasks"; color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium }
                TaskButton { text: "Pause all" }
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "book-image"; title: "Adding shared album"; stateText: "50%"; percent: 50
                detail: "Wallpapers (2) · 64 of 128 added"
                note: "41 were already in your library. 2 deleted on Gelbooru are skipped."
                actions: [{ id: "pause", label: "Pause" }, { id: "cancel", label: "Cancel", quiet: true }]
            }
        }
    }
}
