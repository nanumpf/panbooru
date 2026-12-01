import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Body of a library page (CollectionView look): heading row, search row, an optional muted
// explanation line, then the justified gallery. `weaker` tiles follow a quiet "Weaker matches"
// divider. Children are overlays.
Item {
    id: root
    anchors.fill: parent
    property string title: "Favorites"
    property alias search: bar
    property string explanation: ""
    property var tiles: []
    property var weaker: []
    property string dividerText: qsTr("Weaker matches")
    property Component titleLeading: null
    property Component titleTrailing: null
    default property alias overlays: top.data
    readonly property real galleryY: header.height

    Column {
        x: 14; y: root.galleryY
        width: root.width - 28
        spacing: 0
        MockGallery { id: gal; width: parent.width; tiles: root.tiles }
        Item {
            visible: root.weaker.length > 0
            width: parent.width; height: 40
            Rectangle { x: 12; width: parent.width - 24; y: 20; height: 1; color: Theme.separator; opacity: 0.8 }
            Rectangle {
                anchors.centerIn: parent
                width: dt.implicitWidth + 24; height: 22; radius: 11
                color: Theme.background
                Text { id: dt; anchors.centerIn: parent; text: root.dividerText; color: Theme.textFaint
                       font.pixelSize: 11; font.family: Theme.fontFamily }
            }
        }
        MockGallery { visible: root.weaker.length > 0; width: parent.width; tiles: root.weaker }
    }

    Rectangle {
        id: header
        width: root.width
        height: col.implicitHeight + 24
        color: Theme.background
        ColumnLayout {
            id: col
            x: 26; y: 10
            width: parent.width - 52
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 34
                spacing: 12
                Loader { sourceComponent: root.titleLeading; visible: root.titleLeading !== null }
                Text {
                    text: root.title
                    color: Theme.text
                    font.pixelSize: 22; font.weight: Font.Medium; font.family: Theme.fontFamily
                }
                Item { Layout.fillWidth: true }
                Loader { sourceComponent: root.titleTrailing; visible: root.titleTrailing !== null }
            }
            LibSearchBar { id: bar; Layout.fillWidth: true }
            Text {
                visible: root.explanation !== ""
                Layout.fillWidth: true
                text: root.explanation
                textFormat: Text.StyledText
                wrapMode: Text.Wrap
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
            }
        }
    }
    Item { id: top; anchors.fill: parent }
}
