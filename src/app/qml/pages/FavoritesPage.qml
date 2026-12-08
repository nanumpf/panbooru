import QtQuick
import Panbooru

// Favorites: library search, gallery, viewer.
Item {
    id: page
    property var params: ({})

    CollectionView {
        anchors.fill: parent
        kind: "favorites"
        route: page.params
    }
}
