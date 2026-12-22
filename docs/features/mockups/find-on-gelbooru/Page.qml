import QtQuick
import Panbooru
import "../kit"

// An Explore page scrolled past its search row: gallery with the navigation pill above it.
// Children are overlays over the content area.
AppFrame {
    id: page
    property int seed: 41
    default property alias overlays: over.data
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red, active: true }, { label: "scenery sky", icon: "search" } ]
    MockGallery { id: g; x: 12; y: -70; width: parent.width - 24; tiles: g.sample(34, page.seed) }
    NavPill { x: 20; y: 14 }
    Item { id: over; anchors.fill: parent }
}
