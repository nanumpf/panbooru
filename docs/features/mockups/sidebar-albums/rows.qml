import QtQuick
import Panbooru
import "../kit"

// Sidebar album rows: today's row next to four directions. Each column is the sidebar's middle
// part (views, ALBUMS, albums, destinations) at the real width. Red guides mark the shared
// left edges: icon/cover column and text column.
Rectangle {
    id: page
    width: 30 + 5 * (Theme.sidebarWidth + 30)
    height: 730
    color: "#0c0d10"

    readonly property var albums: [
        { n: "Wallpapers", hue: 0.58, seed: 3, c: "214", active: true },
        { n: "Sketches", hue: 0.08, seed: 5, c: "38" },
        { n: "Landscapes", hue: 0.33, seed: 9, c: "1,204", temp: true },
        { n: "Portrait studies of the long winter", hue: 0.92, seed: 2, c: "61" },
        { n: "Inbox", empty: true, c: "0" }
    ]
    readonly property var views: [
        { n: "kantoku", icon: "artist", color: Theme.red },
        { n: "scenery sky", icon: "search" }
    ]
    readonly property var dests: [
        { n: "Albums", icon: "book-image" }, { n: "Favorites", icon: "heart" },
        { n: "Saved searches", icon: "saved" }, { n: "Settings", icon: "settings" }
    ]

    // --- shared pieces -------------------------------------------------------------------------
    component Caption: Column {
        property string title
        property string note
        spacing: 4
        width: Theme.sidebarWidth
        height: 72
        Text { text: title; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
        Text { text: note; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily
               width: parent.width; wrapMode: Text.WordWrap; lineHeight: 1.15 }
    }

    // A plain row with a 15px icon centred in the icon column.
    component IconRow: Item {
        property string label
        property string icon
        property color tint: "#a5a9b4"
        property bool active: false
        property int slotX: 10
        property int slotW: 25
        property int textX: 45
        width: parent.width; height: 33
        Rectangle { anchors.fill: parent; anchors.topMargin: 1; anchors.bottomMargin: 1; radius: 8
                    color: active ? "#252a35" : "transparent" }
        Icon { x: slotX + (slotW - 15) / 2; anchors.verticalCenter: parent.verticalCenter; name: icon; size: 15; color: tint }
        Text { x: textX; anchors.verticalCenter: parent.verticalCenter; text: label; color: active ? "#f1f1f7" : "#a5a9b4"
               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
    }

    component Header: Text {
        text: "ALBUMS"; color: "#6e7482"
        font.pixelSize: 9; font.weight: Font.DemiBold; font.letterSpacing: 1.6; font.family: Theme.fontFamily
    }

    component Rule: Rectangle { width: parent.width; height: 1; color: "#262932" }

    component Guide: Rectangle { width: 1; color: "#e0505a"; opacity: 0.55 }

    // Row background: active fill, temporary dashed outline.
    component RowBg: Item {
        property bool active: false
        property bool temp: false
        anchors.fill: parent; anchors.topMargin: 1; anchors.bottomMargin: 1
        Rectangle { anchors.fill: parent; radius: 8; color: active ? "#252a35" : "transparent" }
        Dashed { anchors.fill: parent; visible: temp }
    }

    // Empty album: icon in a quiet squircle.
    component EmptyCover: Rectangle {
        radius: 7; color: "#1b1e25"; border.width: 1; border.color: "#282c35"
        Icon { anchors.centerIn: parent; name: "book-image"; size: 14; color: "#6e7482" }
    }

    component Panel: Rectangle {
        default property alias body: inner.data
        property int inset: 8
        width: Theme.sidebarWidth; height: 580
        color: "#101115"; radius: 10
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#22242b" }
        Item { id: inner; x: inset; y: 14; width: parent.width - 21; height: parent.height - 14 }
    }

    // --- columns -------------------------------------------------------------------------------
    Row {
        x: 30; y: 28
        spacing: 30

        // Now -------------------------------------------------------------------------------
        Column {
            spacing: 14
            Caption { title: "Now"; note: "Icon 20 px from the edge (10 + 10). Cover at 10, text 45, ALBUMS at 12, New search text at 40. Album rows 36, views 33." }
            Panel {
                inset: 10
                Column {
                    width: parent.width - 4
                    spacing: 2
                    Repeater { model: page.views
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon
                                  tint: modelData.color || "#a5a9b4" } }
                    Item { width: 1; height: 18 }
                    Rule {}
                    Item { width: 1; height: 14 }
                    Header { x: 2 }
                    Item { width: 1; height: 9 }
                    Repeater { model: page.albums
                        Item {
                            required property var modelData
                            width: parent.width; height: 36
                            RowBg { active: !!modelData.active; temp: !!modelData.temp }
                            Tile { visible: !modelData.empty; x: 10; anchors.verticalCenter: parent.verticalCenter
                                   width: 25; height: 25; radius: 6; hue: modelData.hue || 0; seed: modelData.seed || 1 }
                            Icon { visible: !!modelData.empty; x: 15; anchors.verticalCenter: parent.verticalCenter
                                   name: "book-image"; size: 15; color: "#a5a9b4" }
                            Text { x: 45; width: parent.width - 55; anchors.verticalCenter: parent.verticalCenter
                                   text: modelData.n; elide: Text.ElideRight
                                   color: modelData.active ? "#f1f1f7" : "#a5a9b4"; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        } }
                    Item { width: 1; height: 12 }
                    Rule {}
                    Item { width: 1; height: 10 }
                    Repeater { model: page.dests
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon } }
                }
                Guide { x: 10; height: 550 }
                Guide { x: 45; height: 550 }
            }
        }

        // A: Thumbnail -------------------------------------------------------------------------
        Column {
            spacing: 14
            Caption { title: "A  Thumbnail"; note: "Icon 14 px from the edge. Bigger cover (30) on one 6 / 44 grid for every row, header on the cover edge, post count at the right." }
            Panel {
                Column {
                    width: parent.width
                    spacing: 2
                    Repeater { model: page.views
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon
                                  tint: modelData.color || "#a5a9b4"; slotX: 6; slotW: 30; textX: 44 } }
                    Item { width: 1; height: 18 }
                    Rule {}
                    Item { width: 1; height: 14 }
                    Header { x: 6 }
                    Item { width: 1; height: 8 }
                    Repeater { model: page.albums
                        Item {
                            required property var modelData
                            width: parent.width; height: 40
                            RowBg { active: !!modelData.active; temp: !!modelData.temp }
                            Tile { visible: !modelData.empty; x: 6; anchors.verticalCenter: parent.verticalCenter
                                   width: 30; height: 30; radius: 7; hue: modelData.hue || 0; seed: modelData.seed || 1 }
                            EmptyCover { visible: !!modelData.empty; x: 6; anchors.verticalCenter: parent.verticalCenter; width: 30; height: 30 }
                            Text { x: 44; width: parent.width - 44 - countA.width - 18; anchors.verticalCenter: parent.verticalCenter
                                   text: modelData.n; elide: Text.ElideRight
                                   color: modelData.active ? "#f1f1f7" : "#a5a9b4"; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                            Text { id: countA; anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                                   text: modelData.c; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
                                   font.features: { "tnum": 1 } }
                        } }
                    Item { width: 1; height: 12 }
                    Rule {}
                    Item { width: 1; height: 10 }
                    Repeater { model: page.dests
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon; slotX: 6; slotW: 30; textX: 44 } }
                }
                Guide { x: 6; height: 550 }
                Guide { x: 44; height: 550 }
            }
        }

        // B: Banner ----------------------------------------------------------------------------
        Column {
            spacing: 14
            Caption { title: "B  Banner"; note: "The cover fills the whole row, darkened toward the name. Text on the same 44 line as the views." }
            Panel {
                Column {
                    width: parent.width
                    spacing: 2
                    Repeater { model: page.views
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon
                                  tint: modelData.color || "#a5a9b4"; slotX: 6; slotW: 30; textX: 44 } }
                    Item { width: 1; height: 18 }
                    Rule {}
                    Item { width: 1; height: 14 }
                    Header { x: 6 }
                    Item { width: 1; height: 8 }
                    Column {
                        width: parent.width
                        spacing: 4
                        Repeater { model: page.albums
                            Item {
                                required property var modelData
                                width: parent.width; height: 42
                                SquircleMask {
                                    anchors.fill: parent; radius: 9
                                    Rectangle { anchors.fill: parent; color: "#1b1e25" }
                                    Art { visible: !modelData.empty; anchors.fill: parent; hue: modelData.hue || 0; seed: modelData.seed || 1; light: 0.5 }
                                    Rectangle {
                                        anchors.fill: parent
                                        gradient: Gradient { orientation: Gradient.Horizontal
                                            GradientStop { position: 0.0; color: "#e6101115" }
                                            GradientStop { position: 0.55; color: modelData.active ? "#66101115" : "#99101115" }
                                            GradientStop { position: 1.0; color: modelData.active ? "#10101115" : "#40101115" } }
                                    }
                                }
                                Rectangle { anchors.fill: parent; radius: 9; color: "transparent"
                                            border.width: modelData.active ? 1 : 0; border.color: "#c4d0e4" }
                                Dashed { anchors.fill: parent; r: 9; visible: !!modelData.temp; stroke: "#8a93a3" }
                                Icon { visible: !!modelData.empty; x: 6 + 7; anchors.verticalCenter: parent.verticalCenter
                                       name: "book-image"; size: 15; color: "#6e7482" }
                                Text { x: 44; width: parent.width - 58; anchors.verticalCenter: parent.verticalCenter
                                       text: modelData.n; elide: Text.ElideRight
                                       color: modelData.active ? "#ffffff" : "#d6d9e0"; font.pixelSize: Theme.fontSize
                                       font.weight: modelData.active ? Font.DemiBold : Font.Normal; font.family: Theme.fontFamily }
                            } }
                    }
                    Item { width: 1; height: 12 }
                    Rule {}
                    Item { width: 1; height: 10 }
                    Repeater { model: page.dests
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon; slotX: 6; slotW: 30; textX: 44 } }
                }
                Guide { x: 6; height: 550 }
                Guide { x: 44; height: 550 }
            }
        }

        // C: Mosaic ----------------------------------------------------------------------------
        Column {
            spacing: 14
            Caption { title: "C  Mosaic"; note: "The album's four cover slots as a 2x2 tile, like the album card. Same 6 / 44 grid as A." }
            Panel {
                Column {
                    width: parent.width
                    spacing: 2
                    Repeater { model: page.views
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon
                                  tint: modelData.color || "#a5a9b4"; slotX: 6; slotW: 30; textX: 44 } }
                    Item { width: 1; height: 18 }
                    Rule {}
                    Item { width: 1; height: 14 }
                    Header { x: 6 }
                    Item { width: 1; height: 8 }
                    Repeater { model: page.albums
                        Item {
                            id: mrow
                            required property var modelData
                            width: parent.width; height: 40
                            RowBg { active: !!mrow.modelData.active; temp: !!mrow.modelData.temp }
                            SquircleMask {
                                visible: !mrow.modelData.empty
                                x: 6; anchors.verticalCenter: parent.verticalCenter; width: 30; height: 30; radius: 7
                                Grid {
                                    anchors.fill: parent; columns: 2; spacing: 1
                                    Repeater { model: 4
                                        Art { required property int index; width: 14.5; height: 14.5
                                              hue: ((mrow.modelData.hue || 0) + index * 0.05) % 1; seed: (mrow.modelData.seed || 1) + index * 3 } }
                                }
                            }
                            EmptyCover { visible: !!mrow.modelData.empty; x: 6; anchors.verticalCenter: parent.verticalCenter; width: 30; height: 30 }
                            Text { x: 44; width: parent.width - 58; anchors.verticalCenter: parent.verticalCenter
                                   text: mrow.modelData.n; elide: Text.ElideRight
                                   color: mrow.modelData.active ? "#f1f1f7" : "#a5a9b4"; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        } }
                    Item { width: 1; height: 12 }
                    Rule {}
                    Item { width: 1; height: 10 }
                    Repeater { model: page.dests
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon; slotX: 6; slotW: 30; textX: 44 } }
                }
                Guide { x: 6; height: 550 }
                Guide { x: 44; height: 550 }
            }
        }

        // D: Cards -----------------------------------------------------------------------------
        Column {
            spacing: 14
            Caption { title: "D  Cover cards"; note: "Two-up grid of wide covers with the name underneath. Most image, fewest albums per height." }
            Panel {
                Column {
                    width: parent.width
                    spacing: 2
                    Repeater { model: page.views
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon
                                  tint: modelData.color || "#a5a9b4"; slotX: 6; slotW: 30; textX: 44 } }
                    Item { width: 1; height: 18 }
                    Rule {}
                    Item { width: 1; height: 14 }
                    Header { x: 6 }
                    Item { width: 1; height: 8 }
                    Grid {
                        x: 6
                        columns: 2
                        columnSpacing: 6; rowSpacing: 8
                        Repeater { model: page.albums.slice(0, 4)
                            Column {
                                required property var modelData
                                spacing: 5
                                Item {
                                    width: 104; height: 58
                                    Tile { anchors.fill: parent; radius: 9; hue: modelData.hue; seed: modelData.seed }
                                    Rectangle { anchors.fill: parent; anchors.margins: -2; radius: 11; color: "transparent"
                                                border.width: modelData.active ? 1.5 : 0; border.color: "#c4d0e4" }
                                    Dashed { anchors.fill: parent; anchors.margins: -2; r: 11; visible: !!modelData.temp; stroke: "#8a93a3" }
                                }
                                Text { width: 104; text: modelData.n; elide: Text.ElideRight; leftPadding: 2
                                       color: modelData.active ? "#f1f1f7" : "#a5a9b4"; font.pixelSize: 12; font.family: Theme.fontFamily }
                            } }
                    }
                    Item { width: 1; height: 14 }
                    Rule {}
                    Item { width: 1; height: 10 }
                    Repeater { model: page.dests
                        IconRow { required property var modelData; label: modelData.n; icon: modelData.icon; slotX: 6; slotW: 30; textX: 44 } }
                }
                Guide { x: 6; height: 550 }
                Guide { x: 44; height: 550 }
            }
        }
    }
}
