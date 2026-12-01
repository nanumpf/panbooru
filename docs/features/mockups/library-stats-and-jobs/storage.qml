import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Storage page: opened from Albums (header button), Settings > Storage and the album info panel.
// Not a sidebar destination. Totals bar, albums by size (exclusive / shared split), growth.
Frame {
    id: frame
    sidebar.page: "albums"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]

    component Label: Text { color: "#87909d"; font.pixelSize: 10; font.family: Theme.fontFamily }
    component Big: Text { color: Theme.text; font.pixelSize: 17; font.weight: Font.Medium; font.features: { "tnum": 1 } }
    component SectionTitle: Text { color: "#e4e8f0"; font.pixelSize: 15; font.weight: Font.Medium }
    component Swatch: Row {
        property color c; property string t; property string v
        spacing: 7
        Rectangle { width: 8; height: 8; radius: 2; color: parent.c; anchors.verticalCenter: parent.verticalCenter }
        Text { text: parent.t; color: Theme.textMuted; font.pixelSize: 12 }
        Text { text: parent.v; color: Theme.text; font.pixelSize: 12; font.features: { "tnum": 1 } }
    }

    // header (same placement as Settings)
    Item {
        width: parent.width; height: 68
        Row {
            x: 22; anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            IconButton { iconName: "left"; label: "Back to Albums"; anchors.verticalCenter: parent.verticalCenter }
            Text { text: "Storage"; color: Theme.text; font.pixelSize: 22; font.weight: Font.DemiBold; anchors.verticalCenter: parent.verticalCenter }
        }
    }

    ColumnLayout {
        x: 32; y: 84
        width: 860
        spacing: 0

        // ---- totals ----
        RowLayout {
            Layout.fillWidth: true
            spacing: 0
            Column {
                Layout.fillWidth: true; spacing: 2
                Text { text: "18.6 GB"; color: Theme.text; font.pixelSize: 30; font.weight: Font.Medium; font.features: { "tnum": 1 } }
                Text { text: "Panbooru library on this Mac · 212 GB free on the disk"; color: Theme.textMuted; font.pixelSize: 12 }
            }
            PbButton { text: "Show in Finder"; variant: "quiet"; Layout.alignment: Qt.AlignBottom }
        }
        Item {
            Layout.fillWidth: true; Layout.preferredHeight: 12; Layout.topMargin: 18
            Row {
                anchors.fill: parent; spacing: 2
                Rectangle { width: parent.width * 0.955; height: parent.height; radius: 3; color: "#9cb5dd" }
                Rectangle { width: parent.width * 0.034; height: parent.height; radius: 3; color: Theme.green }
                Rectangle { width: parent.width * 0.007; height: parent.height; radius: 2; color: Theme.yellow }
            }
        }
        Row {
            Layout.topMargin: 12; spacing: 26
            Swatch { c: "#9cb5dd"; t: "Originals"; v: "17.8 GB" }
            Swatch { c: Theme.green; t: "Thumbnails and previews"; v: "640 MB" }
            Swatch { c: Theme.yellow; t: "Database"; v: "41 MB" }
            Swatch { c: "#5b6472"; t: "Temporary"; v: "12 MB" }
        }

        // ---- counts ----
        Rectangle { Layout.fillWidth: true; Layout.topMargin: 26; Layout.bottomMargin: 20; Layout.preferredHeight: 1; color: Theme.separator; opacity: 0.6 }
        RowLayout {
            Layout.fillWidth: true; spacing: 0
            Repeater {
                model: [ { k: "Saved posts", v: "9,842" }, { k: "Originals on disk", v: "9,790" }, { k: "Not downloaded", v: "52" },
                         { k: "Favorites", v: "4.6 GB" }, { k: "Only in Favorites", v: "2.3 GB" } ]
                Column { required property var modelData; Layout.fillWidth: true; spacing: 4
                    Label { text: modelData.k } Big { text: modelData.v } }
            }
        }

        // ---- albums by size ----
        Rectangle { Layout.fillWidth: true; Layout.topMargin: 22; Layout.bottomMargin: 18; Layout.preferredHeight: 1; color: Theme.separator; opacity: 0.6 }
        RowLayout {
            Layout.fillWidth: true
            SectionTitle { text: "Albums by size"; Layout.fillWidth: true }
            Swatch { c: "#9cb5dd"; t: "Only in this album"; v: "" }
            Item { width: 16 }
            Swatch { c: "#5a6f92"; t: "Shared"; v: "" }
        }
        ColumnLayout {
            Layout.fillWidth: true; Layout.topMargin: 14
            spacing: 10
            Repeater {
                model: [
                    { n: "Wallpapers", h: 0.58, ex: 2.1, sh: 1.3 },
                    { n: "Scenery", h: 0.33, ex: 1.9, sh: 0.7 },
                    { n: "Character studies", h: 0.92, ex: 1.2, sh: 1.1 },
                    { n: "Sketches", h: 0.08, ex: 1.4, sh: 0.2 },
                    { n: "Reference", h: 0.72, ex: 0.6, sh: 0.5 },
                    { n: "Phone backgrounds", h: 0.48, ex: 0.3, sh: 0.6 },
                    { n: "Animated", h: 0.15, ex: 0.7, sh: 0.0 }
                ]
                delegate: RowLayout {
                    required property var modelData
                    readonly property real unit: 560 / 3.4
                    Layout.fillWidth: true; Layout.preferredHeight: 26
                    spacing: 12
                    Tile { width: 24; height: 24; radius: 6; hue: modelData.h; seed: 7 }
                    Text { Layout.preferredWidth: 150; text: modelData.n; color: Theme.text; font.pixelSize: 13; elide: Text.ElideRight }
                    Item {
                        Layout.fillWidth: true; Layout.preferredHeight: 10
                        Row {
                            spacing: 2; height: parent.height
                            Rectangle { width: modelData.ex * unit; height: parent.height; radius: 3; color: "#9cb5dd" }
                            Rectangle { visible: modelData.sh > 0; width: modelData.sh * unit; height: parent.height; radius: 3; color: "#5a6f92" }
                        }
                    }
                    Text { Layout.preferredWidth: 64; horizontalAlignment: Text.AlignRight
                           text: (modelData.ex + modelData.sh).toFixed(1) + " GB"; color: Theme.textMuted; font.pixelSize: 12; font.features: { "tnum": 1 } }
                }
            }
            Text { text: "Show all 23 albums"; color: "#abbfdc"; font.pixelSize: 12; Layout.leftMargin: 36; Layout.topMargin: 2 }
        }

        // ---- growth ----
        Rectangle { Layout.fillWidth: true; Layout.topMargin: 22; Layout.bottomMargin: 18; Layout.preferredHeight: 1; color: Theme.separator; opacity: 0.6 }
        RowLayout {
            Layout.fillWidth: true
            SectionTitle { text: "Added per month"; Layout.fillWidth: true }
            Text { text: "Last 12 months · +6.1 GB"; color: Theme.textMuted; font.pixelSize: 12 }
        }
        Item {
            Layout.fillWidth: true; Layout.preferredHeight: 110; Layout.topMargin: 14
            Row {
                anchors.bottom: parent.bottom; anchors.bottomMargin: 18
                spacing: 14
                Repeater {
                    model: [0.3, 0.45, 0.2, 0.6, 0.5, 0.35, 0.9, 0.55, 0.4, 0.7, 1.0, 0.25]
                    Item {
                        required property var modelData
                        required property int index
                        width: 58; height: 80
                        Rectangle { anchors.bottom: parent.bottom; width: 58; height: 80 * modelData; radius: 3; color: index === 11 ? "#5a6f92" : "#9cb5dd" }
                    }
                }
            }
            Row {
                anchors.bottom: parent.bottom
                spacing: 14
                Repeater {
                    model: ["Dec", "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov"]
                    Text { required property string modelData; width: 58; horizontalAlignment: Text.AlignHCenter; text: modelData; color: Theme.textFaint; font.pixelSize: 10 }
                }
            }
        }
    }
}
