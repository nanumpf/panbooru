import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Explore viewer on a remote post (not saved). The post is embedded on the fly from the image
// the viewer already shows, and the card searches the library. A near-identical saved post is
// called out in one line.
ViewerFrame {
    id: frame
    hue: 0.08; seed: 5; aspect: 1.5
    panelWidth: 318
    panel: Column {
        x: 0; y: 64
        width: frame.panelWidth - 8
        spacing: 8
        DetailsPanel {
            width: parent.width
            post: ({ width: 3840, height: 2560, rating: "s", score: 87, postedAt: 1764000000000, fileSize: 5120000 })
        }
        SimilarCard {
            width: parent.width
            title: qsTr("Similar in your library")
            state: "remote"
            total: 12
            tiles: [ { hue: 0.08, seed: 5, light: 0.5 }, { hue: 0.06, seed: 18, light: 0.44 },
                     { hue: 0.1, seed: 27, light: 0.48 }, { hue: 0.05, seed: 33, light: 0.4 },
                     { hue: 0.12, seed: 61, light: 0.46 }, { hue: 0.09, seed: 2, light: 0.42 } ]
            note: ""
        }
        // Near-duplicate line, quiet: same glass, one row.
        ViewerGlass {
            width: parent.width; height: 46; radius: 14
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 16; anchors.rightMargin: 14
                spacing: 10
                Tile { width: 26; height: 26; radius: 8; hue: 0.08; seed: 5; light: 0.5; favorite: true }
                Text { Layout.fillWidth: true; text: qsTr("Near-identical copy in Favorites")
                       color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily; elide: Text.ElideRight }
                Text { text: qsTr("Show"); color: "#abbfdc"; font.pixelSize: 12; font.family: Theme.fontFamily }
            }
        }
        TagPanel {
            width: parent.width
            groups: [
                { label: "Copyright", category: "copyright", tags: [ { name: "c", display: "original", count: 1204211 } ] },
                { label: "General", category: "general", tags: [
                    { name: "g1", display: "scenery", count: 210443 }, { name: "g2", display: "sunset", count: 88120 },
                    { name: "g3", display: "sky", count: 401992 } ] }
            ]
        }
    }
}
