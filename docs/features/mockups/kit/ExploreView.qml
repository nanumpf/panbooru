import QtQuick
import Panbooru

// The Explore page body: search bar on top (26 px side margins) and the justified gallery.
// Put overlays (popovers, panels) as children; they are drawn above both.
Item {
    id: root
    anchors.fill: parent
    property alias search: bar
    property alias gallery: gal
    property int tileCount: 40
    property int tileSeed: 3
    property real galleryTop: bar.y + bar.height + 14
    default property alias overlays: top.data
    MockGallery {
        id: gal
        x: 14; y: root.galleryTop
        width: root.width - 28
        tiles: sample(root.tileCount, root.tileSeed)
    }
    SearchBar { id: bar; x: 26; y: 16; width: root.width - 52 }
    Item { id: top; anchors.fill: parent }
}
