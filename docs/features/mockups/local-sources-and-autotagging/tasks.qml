import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Background tasks while a folder is added and auto-tagged: the sidebar task bar and its popover.
Frame {
    id: frame
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    sidebar.albums: [
        { label: "art", hue: 0.62, active: true },
        { label: "sketches", hue: 0.08 },
        { label: "wallpapers", hue: 0.35 },
        { label: "Wallpapers", hue: 0.58 }
    ]
    sidebar.tasks: [
        Item {
            width: parent ? parent.width : 225
            height: 40
            TaskMeter { x: 5; y: 14; width: parent.width - 10; percent: 46 }
            Text {
                x: 5; y: 24; width: parent.width - 10
                text: "3 tasks · 46%"
                color: "#d5dae4"; font.pixelSize: 11; font.features: { "tnum": 1 }
            }
        }
    ]

    AlbumBody { heading: "art"; folder: "~/Pictures/art · watching"; tileSeed: 12 }

    PopupSurface {
        parent: frame
        x: 12
        y: frame.height - height - 50
        width: 332
        height: list.implicitHeight + 12
        ColumnLayout {
            id: list
            x: 6; y: 6
            width: parent.width - 12
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 6
                Layout.bottomMargin: 2
                Layout.minimumHeight: 24
                Text { Layout.fillWidth: true; text: "Background tasks"; color: Theme.text; font.pixelSize: 13; font.weight: Font.Medium }
                TaskButton { text: "Pause all" }
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "book-image"
                title: "Adding ~/Pictures/art"
                stateText: "72%"
                percent: 72
                detail: "802 of 1,109 files"
                detailEnd: "Cloning"
                actions: [{ id: "pause", label: "Pause" }, { id: "cancel", label: "Cancel", quiet: true }]
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "target"
                title: "Auto-tagging art"
                stateText: "41%"
                percent: 41
                detail: "268 on Gelbooru · 187 on this Mac"
                detailEnd: "455 of 1,109"
                actions: [{ id: "pause", label: "Pause" }, { id: "cancel", label: "Cancel", quiet: true }]
            }
            TaskCard {
                Layout.fillWidth: true
                icon: "search"
                title: "SauceNAO lookups"
                stateText: "Waiting"
                tone: "paused"
                percent: 12
                detail: "100 of 841 checked · 31 matched"
                detailEnd: "Resumes 01:00"
                note: "Daily limit reached. Files keep their tags from this Mac until SauceNAO has looked at them."
                actions: [{ id: "review", label: "Review 6 matches" }]
            }
        }
    }
}
