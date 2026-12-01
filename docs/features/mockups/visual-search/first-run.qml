import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// More like this chosen while visual search is off: the Similar view explains and offers to turn
// it on (no modal). Turning on starts the model download in the task strip.
AppFrame {
    VsSidebar {
        parent: sidebar.parent; height: parent.height
        views: [ { label: "kantoku", icon: "artist", color: Theme.red },
                 { label: "Similar · night rain", thumbHue: 0.6, thumbSeed: 11, active: true } ]
    }
    LibraryPage {
        id: page
        title: qsTr("Similar")
        titleLeading: Component {
            Tile { width: 34; height: 34; radius: 10; hue: 0.6; seed: 11; light: 0.5 }
        }
        search.placeholder: qsTr("Narrow with tags…")
        tiles: []
        EmptyState {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 300
            width: 420
            iconName: "image"
            title: qsTr("Find similar images")
            description: qsTr("Visual search finds library images that look like this one, even when no tag says so. It needs a 300 MB model, downloaded once. Images never leave this computer.")
            PbButton { text: qsTr("Turn on"); variant: "primary" }
        }
    }
}
