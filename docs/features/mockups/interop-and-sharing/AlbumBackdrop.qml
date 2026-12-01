import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Album page (CollectionView) as it looks behind the Export sheet: heading row with the new
// "Export…" button, the search row and the gallery.
AppFrame {
    id: root
    property string albumName: "Wallpapers"
    property int seed: 5
    sidebar.albums: [ { label: "Wallpapers", hue: 0.58, active: true }, { label: "Sketches", hue: 0.08 } ]
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red },
                     { label: "hatsune_miku", icon: "character", color: Theme.green },
                     { label: "scenery sky", icon: "search" } ]

    MockGallery {
        x: 14; y: 124
        width: parent.width - 28
        tiles: sample(36, root.seed)
    }
    Rectangle {
        width: parent.width; height: 118
        color: Theme.background
        RowLayout {
            x: 26; y: 10; width: parent.width - 52; height: 34
            spacing: 8
            Text { Layout.fillWidth: true; text: root.albumName; color: Theme.text
                   font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily }
            IconButton { iconName: "shield"; label: "Show in safe mode" }
            PbButton { text: "Export…"; variant: "quiet"; iconName: "external" }
            PbButton { text: "Delete album"; variant: "quiet"; iconName: "trash" }
        }
        SearchBar { x: 26; y: 54; width: parent.width - 52 }
    }
}
