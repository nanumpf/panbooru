import QtQuick
import Panbooru
import "../kit"

// Library viewer, right panel open: the new "Similar" card sits between Details and Tags.
ViewerFrame {
    id: frame
    hue: 0.6; seed: 11; aspect: 0.7
    favorite: true
    panelWidth: 318
    panel: Column {
        x: 0; y: 64
        width: frame.panelWidth - 8
        spacing: 8
        DetailsPanel {
            width: parent.width
            post: ({ width: 2480, height: 3508, rating: "g", score: 214, postedAt: 1726000000000, fileSize: 3460000 })
        }
        SimilarCard {
            width: parent.width
            total: 48
                        tiles: [ { hue: 0.61, seed: 31, light: 0.48 }, { hue: 0.58, seed: 12, light: 0.42, favorite: true },
                     { hue: 0.64, seed: 44, light: 0.5 }, { hue: 0.6, seed: 9, light: 0.38 },
                     { hue: 0.57, seed: 71, light: 0.46 }, { hue: 0.66, seed: 23, light: 0.4 } ]
        }
        TagPanel {
            width: parent.width
            groups: [
                { label: "Artist", category: "artist", tags: [ { name: "a", display: "placeholder artist", count: 1284 } ] },
                { label: "Character", category: "character", tags: [ { name: "c", display: "original character", count: 92011 } ] },
                { label: "General", category: "general", tags: [
                    { name: "g1", display: "1girl", count: 6120344 }, { name: "g2", display: "night", count: 210992 },
                    { name: "g3", display: "rain", count: 74210 }, { name: "g4", display: "umbrella", count: 128830 },
                    { name: "g5", display: "city lights", count: 15022 } ] }
            ]
        }
    }
    FakeTip {
        x: 1262; y: 274
        text: qsTr("More like this"); shortcut: "M"
    }
}
