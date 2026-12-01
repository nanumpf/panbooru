import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"
import "tiles.js" as T

// Favorites: typing words that are not tags. The first suggestion offers to search by
// description; Tab (first suggestion) or a click wraps the words in quotes.
AppFrame {
    sidebar.page: "favorites"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]
    LibraryPage {
        id: page
        title: qsTr("Favorites")
        search.query: "rainy street at night"
        search.focused: true
        search.dirty: true
        search.caret: true
        tiles: T.near(30, 0.0, 0.5, 0.45, 21, 0)

        PopupSurface {
            x: 26 + 0; y: page.search.y + 10 + 44 + 6 + 34 + 10 - 44 + 44
            width: page.search.field.width
            height: list.implicitHeight + 12
            shadow: true
            ColumnLayout {
                id: list
                x: 6; y: 6; width: parent.width - 12
                spacing: 0
                Rectangle {
                    Layout.fillWidth: true; implicitHeight: 38
                    radius: Theme.radiusMenuItem
                    color: Theme.popupHover
                    RowLayout {
                        anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                        spacing: 10
                        Icon { name: "image"; size: 16; color: Theme.text }
                        Text {
                            textFormat: Text.StyledText
                            text: qsTr("Describe") + "  <font color='" + Theme.textMuted + "'>“rainy street at night”</font>"
                            color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily
                        }
                        Item { Layout.fillWidth: true }
                        Text { text: qsTr("Search by what the image shows"); color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                        KeyCaps { shortcut: "Tab" }
                    }
                }
                Rectangle { Layout.fillWidth: true; Layout.topMargin: 5; Layout.bottomMargin: 5; implicitHeight: 1; color: Theme.separator }
                Repeater {
                    model: [ { n: "night", c: 412 }, { n: "night sky", c: 96 }, { n: "nightgown", c: 31 } ]
                    Item {
                        required property var modelData
                        Layout.fillWidth: true; implicitHeight: 32
                        Text { x: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.n; color: Theme.blue
                               font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                               text: modelData.c; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                    }
                }
            }
        }
    }
}
