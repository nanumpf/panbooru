import QtQuick
import Panbooru
import "../kit"

// Viewer details panel with the metadata row: last check, the latest change and a refresh button.
ViewerFrame {
    id: frame
    hue: 0.58; seed: 21; aspect: 0.71
    panelWidth: 330
    panel: Column {
        x: 0; y: 64
        width: frame.panelWidth - 8
        spacing: 8
        DetailsCard {
            width: parent.width
            checked: "Updated 2 Nov 2026"
            change: "4 tags added, 1 removed"
        }
        TagPanel {
            width: parent.width
            groups: [
                { label: "Artist", category: "artist", tags: [ { name: "artist_name", display: "artist name", count: 812 } ] },
                { label: "Character", category: "character", tags: [ { name: "original_character", display: "original character", count: 40211 } ] },
                { label: "Copyright", category: "copyright", tags: [ { name: "original", display: "original", count: 1203344 } ] },
                { label: "Metadata", category: "metadata", tags: [ { name: "highres", display: "highres", count: 5023112 },
                                                                    { name: "absurdres", display: "absurdres", count: 1840221 } ] },
                { label: "General", category: "general", tags: [
                    { name: "1girl", display: "1girl", count: 6912008 },
                    { name: "blue_sky", display: "blue sky", count: 402118 },
                    { name: "cloud", display: "cloud", count: 610334 },
                    { name: "long_hair", display: "long hair", count: 4102331 },
                    { name: "outdoors", display: "outdoors", count: 1220419 },
                    { name: "scenery", display: "scenery", count: 210448 },
                    { name: "smile", display: "smile", count: 3801276 },
                    { name: "solo", display: "solo", count: 5420117 },
                    { name: "white_dress", display: "white dress", count: 390221 } ] }
            ]
        }
    }
}
