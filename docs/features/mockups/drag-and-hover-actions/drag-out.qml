import QtQuick
import QtQuick.Layouts
import QtQuick.Effects
import Panbooru
import "../kit"

// Dragging three selected posts out of the window (to Finder, Discord...). The drag carries
// the selection as files; the ghost is a small fanned stack with the count.
Rectangle {
    id: desk
    width: 1720; height: 960
    color: "#2a2e36"
    // The window, with the desktop to its right where the drag is headed.
    Rectangle { x: 23; y: 29; width: 1442; height: 902; radius: 11; color: "#3c414b" }
AppFrame {
    id: frame
    x: 24; y: 30
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red, active: true },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    function tiles() {
        const t = ex.gallery.sample(34, 5);
        for (const i of [2, 3, 9]) { t[i].selected = true; t[i].dimmed = true; }
        return t;
    }
    ExploreView {
        id: ex
        search.visible: false
        gallery.tiles: frame.tiles()
        // Selection bar (static copy of SearchRow's), replacing the search row.
        RowLayout {
            x: 26; y: 16; width: parent.width - 52; height: 44
            spacing: 8
            IconButton { iconName: "x"; label: "Exit selection"; showTooltip: false }
            Rectangle {
                width: 18; height: 18; radius: 5; color: Theme.accent
                Rectangle { anchors.centerIn: parent; width: 9; height: 2; radius: 1; color: "#172238" }
            }
            Text { text: "3 selected"; color: Theme.text; font.pixelSize: Theme.fontSize; font.weight: Font.Medium
                   font.family: Theme.fontFamily }
            PbButton { text: "Deselect all"; variant: "quiet"; implicitHeight: 30 }
            Item { Layout.fillWidth: true }
            IconButton { iconName: "book-image"; label: "Add to album"; showTooltip: false }
            IconButton { iconName: "heart"; label: "Favorite"; showTooltip: false }
            IconButton { iconName: "download"; label: "Download originals"; showTooltip: false }
        }
    }

}
    // The drag ghost, at the cursor, just past the window's right edge.
    Item {
        x: 1470; y: 400
        width: 190; height: 200
        layer.enabled: true
        layer.effect: MultiEffect { shadowEnabled: true; shadowOpacity: 0.7; shadowBlur: 1.0
                                    shadowVerticalOffset: 10; autoPaddingEnabled: true }
        Tile { x: 18; y: 22; width: 128; height: 150; radius: 14; hue: 0.75; seed: 77; rotation: -8 }
        Tile { x: 34; y: 14; width: 140; height: 105; radius: 14; hue: 0.33; seed: 78; rotation: 6 }
        Tile { x: 22; y: 28; width: 132; height: 160; radius: 14; hue: 0.02; seed: 79 }
        Rectangle {
            x: 136; y: 14; width: 26; height: 26; radius: 13
            color: Theme.blue
            border.width: 2; border.color: Theme.background
            Text { anchors.centerIn: parent; text: "3"; color: "#10192a"; font.pixelSize: 13; font.weight: Font.Bold
                   font.family: Theme.fontFamily }
        }
    }
    Item { x: 1538; y: 490; width: 18; height: 26; z: 10; Cursor {} }
}

