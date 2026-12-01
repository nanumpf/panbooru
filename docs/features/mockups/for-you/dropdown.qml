import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Quiet second entry: in any exploration view, an empty focused search field shows the top
// suggestions in the autocomplete dropdown's place, before anything is typed.
AppFrame {
    id: frame
    Data { id: data }
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red, active: true },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    ExploreView {
        id: ex
        tileSeed: 5
        search.focused: true
        search.dirty: true

        PopupSurface {
            x: 26 + 40; y: 16 + 3 + 38 + 6
            width: ex.search.field.width
            height: col.implicitHeight + 12
            ColumnLayout {
                id: col
                x: 6; y: 6; width: parent.width - 12
                spacing: 0
                Text {
                    Layout.leftMargin: 10; Layout.topMargin: 6; Layout.bottomMargin: 6
                    text: "For you"
                    color: Theme.textMuted; font.pixelSize: 12; font.weight: Font.DemiBold; font.family: Theme.fontFamily
                }
                Repeater {
                    model: [
                        { q: data.t(data.r, "wlop"), why: "You've saved 41 posts by wlop", icon: "artist", c: Theme.red },
                        { q: data.t(data.g, "frieren"), why: "In 27 saved posts, never searched", icon: "character", c: Theme.green },
                        { q: data.t(data.b, "scenery") + " " + data.t(data.b, "night_sky"), why: "Together in 23 saved posts", icon: "search", c: Theme.blue },
                        { q: data.t(data.r, "mika_pikazo"), why: "You've saved 23 posts by mika_pikazo", icon: "artist", c: Theme.red },
                        { q: data.t(data.b, "landscape") + " " + data.t(data.b, "wide_shot"), why: "Like Wallpapers: 22 of its 64 posts", icon: "book-image", c: Theme.textMuted }
                    ]
                    Rectangle {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true; Layout.preferredHeight: 32
                        radius: Theme.radiusMenuItem
                        color: index === 1 ? Theme.popupHover : "transparent"
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                            spacing: 10
                            Icon { name: modelData.icon; size: 14; color: modelData.c }
                            Text { text: modelData.q; textFormat: Text.StyledText; font.pixelSize: Theme.fontSize
                                   font.family: Theme.fontFamily; Layout.fillWidth: true }
                            Text { text: modelData.why; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                        }
                    }
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.topMargin: 5; Layout.bottomMargin: 5
                            Layout.leftMargin: 4; Layout.rightMargin: 4; color: Theme.separator }
                RowLayout {
                    Layout.fillWidth: true; Layout.preferredHeight: 30
                    Layout.leftMargin: 10; Layout.rightMargin: 10
                    Text { text: "All suggestions"; color: Theme.blue; font.pixelSize: 12; font.family: Theme.fontFamily }
                    Item { Layout.fillWidth: true }
                    Text { text: "Enter inserts  ·  Mod+Enter opens in background".replace("Mod", "⌘")
                           color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                }
            }
        }
    }
}
