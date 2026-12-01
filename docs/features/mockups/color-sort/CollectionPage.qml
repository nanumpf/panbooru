import QtQuick
import Panbooru
import "../kit"

// Album / Favorites page body: heading, the collection search row (no save, no dates) and the
// gallery. Children are overlays.
Item {
    id: root
    anchors.fill: parent
    property string heading: "Favorites"
    property alias search: bar
    property alias gallery: gal
    default property alias overlays: top.data
    Text {
        x: 26; y: 10; height: 34
        verticalAlignment: Text.AlignVCenter
        text: root.heading; color: Theme.text
        font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily
    }
    MockGallery { id: gal; x: 14; y: bar.y + bar.height + 14; width: root.width - 28 }
    SearchBar2 { id: bar; x: 26; y: 54; width: root.width - 52; showSave: false; showDates: false }
    Item { id: top; anchors.fill: parent }
}
