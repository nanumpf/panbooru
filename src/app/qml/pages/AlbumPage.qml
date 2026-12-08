import QtQuick
import Panbooru

// One album's contents: search, gallery, viewer. params: {id}.
Item {
    id: page
    property var params: ({})

    CollectionView {
        id: collection
        anchors.fill: parent
        kind: "album"
        route: page.params
        albumId: page.params ? (page.params.id || page.params.section || "") : ""
    }
}
