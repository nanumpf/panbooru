import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"
import "tiles.js" as T

// "More like this" result: a library view of its own, opened from the viewer (All 48, M) or a
// tile's context menu. Ordered by closeness; a quiet divider marks where matches get weak.
AppFrame {
    VsSidebar {
        parent: sidebar.parent; height: parent.height
        views: [ { label: "kantoku", icon: "artist", color: Theme.red },
                 { label: "hatsune_miku", icon: "character", color: Theme.green },
                 { label: "Similar · night rain", thumbHue: 0.6, thumbSeed: 11, active: true } ]
    }
    LibraryPage {
        title: qsTr("Similar")
        titleLeading: Component {
            Tile { width: 34; height: 34; radius: 10; hue: 0.6; seed: 11; light: 0.5 }
        }
        titleTrailing: Component {
            RowLayout {
                spacing: 8
                Text { text: qsTr("In"); color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                PbComboBox { model: [qsTr("Whole library"), qsTr("Favorites"), qsTr("Wallpapers")]; implicitWidth: 168 }
            }
        }
        search.placeholder: qsTr("Narrow with tags…")
        search.ratingActive: true
        explanation: qsTr("48 close matches in your library, closest first. General only.")
        tiles: T.near(15, 0.61, 0.05, 0.44, 4, 5)
        weaker: T.near(16, 0.55, 0.2, 0.42, 9, 0)
    }
}
