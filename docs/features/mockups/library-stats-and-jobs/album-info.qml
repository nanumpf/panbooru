import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Album page with the info panel open (header "Album info" button, the `panel` icon). The panel
// takes width from the gallery like the viewer's details panel; its state is remembered per album.
Frame {
    id: frame
    sidebar.albums: [ { label: "Wallpapers", hue: 0.58, active: true }, { label: "Sketches", hue: 0.08 } ]
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]

    readonly property real panelW: 330
    readonly property real mainW: 1440 - 246 - panelW

    // ---- album page body ----
    MockGallery {
        x: 14; y: 112
        width: frame.mainW - 28
        tiles: sample(30, 12)
    }
    Rectangle {
        width: frame.mainW; height: 106
        color: Theme.background
        RowLayout {
            x: 26; y: 10
            width: parent.width - 52; height: 34
            Text { Layout.fillWidth: true; text: "Wallpapers"; color: Theme.text; font.pixelSize: 22; font.weight: Font.Medium; elide: Text.ElideRight }
            IconButton { iconName: "panel"; label: "Album info"; active: true }
            IconButton { iconName: "shield"; label: "Show in safe mode" }
            PbButton { text: "Delete album"; variant: "quiet"; iconName: "trash" }
        }
        Item {
            x: 26; y: 54; width: parent.width - 52; height: 44; clip: true
            SearchBar { x: -40; width: parent.width + 40 }
        }
    }

    // ---- info panel ----
    Rectangle {
        x: frame.mainW; width: frame.panelW; height: 900
        color: "#101115"
        Rectangle { width: 1; height: parent.height; color: "#22242b" }

        component Label: Text { color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
        component Value: Text { color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily }
        component Head: Text { color: "#c6cdd8"; font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        component Field: Column {
            property string k; property string v; property color tint: Theme.text
            Layout.fillWidth: true; Layout.preferredWidth: 1
            spacing: 3
            Label { text: parent.k }
            Value { text: parent.v; color: parent.tint }
        }
        component Ranked: RowLayout {
            property string name; property string count; property color tint: Theme.blue
            Layout.fillWidth: true
            Text { Layout.fillWidth: true; text: parent.name; color: parent.tint; font.pixelSize: 12; elide: Text.ElideRight }
            Text { text: parent.count; color: "#6e7887"; font.pixelSize: 10; font.features: { "tnum": 1 } }
        }

        ColumnLayout {
            x: 22; y: 10
            width: parent.width - 40
            spacing: 0
            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 34
                Text { Layout.fillWidth: true; text: "Album info"; color: Theme.text; font.pixelSize: 15; font.weight: Font.Medium }
                IconButton { iconName: "x"; label: "Close"; iconSize: 16 }
            }
            // Small fan, primary centered
            Item {
                Layout.fillWidth: true; Layout.preferredHeight: 150; Layout.topMargin: 12
                Repeater {
                    model: [ { r: -9, dx: -34, h: 0.62, s: 3 }, { r: 9, dx: 34, h: 0.55, s: 5 }, { r: 0, dx: 0, h: 0.58, s: 21 } ]
                    Tile {
                        required property var modelData
                        width: 104; height: 134; radius: 16
                        x: (parent.width - width) / 2 + modelData.dx; y: 8
                        rotation: modelData.r
                        hue: modelData.h; seed: modelData.s; light: 0.5
                    }
                }
            }
            Text { Layout.topMargin: 14; Layout.alignment: Qt.AlignHCenter; text: "1,284 posts"; color: Theme.textMuted; font.pixelSize: 12 }

            Rectangle { Layout.fillWidth: true; Layout.topMargin: 18; Layout.bottomMargin: 16; Layout.preferredHeight: 1; color: "#262932" }

            Head { text: "Disk" }
            // exclusive / shared bar
            Item {
                Layout.fillWidth: true; Layout.preferredHeight: 8; Layout.topMargin: 10
                Rectangle { anchors.fill: parent; radius: 3; color: "#292f3c" }
                Rectangle { width: parent.width * 0.62; height: parent.height; radius: 3; color: "#9cb5dd" }
                Rectangle { x: parent.width * 0.62 + 2; width: parent.width * 0.38 - 2; height: parent.height; radius: 3; color: "#5a6f92" }
            }
            GridLayout {
                Layout.fillWidth: true; Layout.topMargin: 12
                columns: 2; columnSpacing: 12; rowSpacing: 13
                Field { k: "On disk"; v: "3.4 GB" }
                Field { k: "Only in this album"; v: "2.1 GB"; tint: "#bcd0ee" }
                Field { k: "Shared with other albums"; v: "1.3 GB" }
                Field { k: "Not downloaded"; v: "12 posts" }
            }

            Rectangle { Layout.fillWidth: true; Layout.topMargin: 18; Layout.bottomMargin: 16; Layout.preferredHeight: 1; color: "#262932" }

            GridLayout {
                Layout.fillWidth: true
                columns: 2; columnSpacing: 12; rowSpacing: 13
                Field { k: "Created"; v: "3 Jan 2025" }
                Field { k: "Last added"; v: "2 days ago" }
                Field { k: "Posted"; v: "2014 – 2026" }
                Field { k: "Videos"; v: "18" }
            }

            Rectangle { Layout.fillWidth: true; Layout.topMargin: 18; Layout.bottomMargin: 16; Layout.preferredHeight: 1; color: "#262932" }

            Head { text: "Top artists" }
            ColumnLayout {
                Layout.fillWidth: true; Layout.topMargin: 8; spacing: 6
                Ranked { name: "artist name"; count: "212"; tint: Theme.red }
                Ranked { name: "another artist"; count: "97"; tint: Theme.red }
                Ranked { name: "third artist"; count: "41"; tint: Theme.red }
            }
            Head { text: "Top characters"; Layout.topMargin: 16 }
            ColumnLayout {
                Layout.fillWidth: true; Layout.topMargin: 8; spacing: 6
                Ranked { name: "original character"; count: "388"; tint: Theme.green }
                Ranked { name: "hatsune miku"; count: "64"; tint: Theme.green }
            }

            Rectangle { Layout.fillWidth: true; Layout.topMargin: 18; Layout.bottomMargin: 14; Layout.preferredHeight: 1; color: "#262932" }
            RowLayout {
                Layout.fillWidth: true
                Column {
                    Layout.fillWidth: true; spacing: 3
                    Label { text: "Metadata" }
                    Value { text: "Checked 3 weeks ago" }
                    Text { text: "6 deleted on Gelbooru"; color: "#abbfdc"; font.pixelSize: 12 }
                }
                IconButton { Layout.alignment: Qt.AlignTop; iconName: "retry"; label: "Refresh metadata"; iconSize: 16; iconColor: "#c6cdd8" }
            }
            Text { Layout.topMargin: 18; text: "Storage overview"; color: "#abbfdc"; font.pixelSize: 12 }
        }
    }
}
