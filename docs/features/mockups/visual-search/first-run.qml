import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// A description searched while visual search is off: the gallery area explains and offers to
// turn it on (no modal). Turning on starts the model download in the task strip.
AppFrame {
    sidebar.page: "favorites"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "scenery sky", icon: "search" } ]
    LibraryPage {
        id: page
        title: qsTr("Favorites")
        search.query: "“rainy street at night”"
        tiles: []
        EmptyState {
            anchors.horizontalCenter: parent.horizontalCenter
            y: 300
            width: 420
            iconName: "image"
            title: qsTr("Search by description")
            description: qsTr("Visual search finds images by what they show, even when no tag says so. It needs a 300 MB model, downloaded once. Images never leave this computer.")
            PbButton { text: qsTr("Turn on"); variant: "primary" }
            PbButton { text: qsTr("Search as tags"); variant: "quiet" }
        }
    }
}
