import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// An album page (collections/CollectionView.qml): heading row, search row, gallery.
// `folder` shows the quiet linked-folder cue next to the heading.
Item {
    id: root
    anchors.fill: parent
    property string heading: "art"
    property string folder: ""
    property alias gallery: gal
    property int tileCount: 36
    property int tileSeed: 9
    default property alias overlays: top.data
    MockGallery {
        id: gal
        x: 14; y: 112
        width: root.width - 28
        tiles: sample(root.tileCount, root.tileSeed)
    }
    Rectangle {
        width: root.width; height: 106; color: Theme.background
        RowLayout {
            x: 26; y: 10; width: parent.width - 52; height: 34
            spacing: 10
            Text { text: root.heading; color: Theme.text; font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily }
            Text {
                visible: root.folder !== ""
                Layout.alignment: Qt.AlignBaseline
                text: root.folder
                color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
            }
            Item { Layout.fillWidth: true }
            IconButton { iconName: "shield"; label: "Show in safe mode" }
            PbButton { text: "Delete album"; variant: "quiet"; iconName: "trash" }
        }
        SearchBar { x: 26; y: 54; width: parent.width - 52 }
    }
    Item { id: top; anchors.fill: parent }
}
