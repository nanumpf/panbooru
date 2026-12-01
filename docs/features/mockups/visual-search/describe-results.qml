import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"
import "tiles.js" as T

// Favorites: a tag narrows exactly, the quoted description ranks what is left. Sort switches to
// Relevance on its own (tinted sort icon); the explanation line says what happened.
AppFrame {
    sidebar.page: "favorites"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "hatsune_miku", icon: "character", color: Theme.green }, { label: "scenery sky", icon: "search" } ]
    LibraryPage {
        id: page
        title: qsTr("Favorites")
        search.richQuery: "<font color='" + Theme.blue + "'>umbrella</font>&nbsp; “rainy street at night”"
        search.query: "x"
        search.sortActive: true
        explanation: qsTr("212 posts tagged umbrella, closest to “rainy street at night” first. 14 strong matches.")
        tiles: T.near(14, 0.63, 0.04, 0.3, 31, 0)
        weaker: T.near(20, 0.5, 0.35, 0.42, 37, 0)
        // Sort popover with the new Relevance entry.
        PopupSurface {
            x: page.search.field.x + 26 + page.search.field.width - 4 - 30 * 2 - 2 - 30
            y: 10 + 34 + 10 + 44 + 6
            width: sortCol.implicitWidth + 18; height: sortCol.implicitHeight + 18
            ColumnLayout {
                id: sortCol
                x: 9; y: 9
                spacing: 2
                Text { text: qsTr("Sorting"); Layout.leftMargin: 4; color: Theme.textMuted
                       font.pixelSize: 12; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
                Repeater {
                    model: [ { t: qsTr("Relevance"), on: true, hint: qsTr("With a description") },
                             { t: qsTr("Date added") }, { t: qsTr("Newest") }, { t: qsTr("Oldest") },
                             { t: qsTr("Highest score") }, { t: qsTr("Random") } ]
                    RowLayout {
                        required property var modelData
                        Layout.preferredWidth: 220; implicitHeight: 28
                        spacing: 10
                        Rectangle {
                            Layout.leftMargin: 4
                            width: 18; height: 18; radius: 9; color: Theme.fieldBg
                            border.width: 1; border.color: modelData.on ? Theme.accent : "#46506a"
                            Rectangle { anchors.centerIn: parent; visible: !!modelData.on; width: 10; height: 10; radius: 5; color: Theme.accent }
                        }
                        Text { text: modelData.t; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        Item { Layout.fillWidth: true }
                        Text { visible: !!modelData.hint; text: modelData.hint || ""; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                    }
                }
            }
        }
    }
}
