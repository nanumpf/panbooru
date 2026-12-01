import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Early library: too few saved posts to tell taste from noise. The shelf shrinks to one quiet
// line with progress instead of guessing; the latest posts move up.
AppFrame {
    id: frame
    sidebar.views: [ { label: "New search", icon: "search", active: true } ]
    sidebar.albums: [ { label: "Wallpapers", hue: 0.58 } ]
    ExploreView {
        galleryTop: 230
        tileSeed: 14
        tileCount: 30
        Item {
            x: 26; y: 86
            width: parent.width - 52; height: 92
            Text { id: h; text: "For you"; color: Theme.text; font.pixelSize: 16; font.weight: Font.DemiBold
                   font.family: Theme.fontFamily }
            Rectangle {
                y: 40; width: parent.width; height: 56
                radius: 13
                color: "transparent"; border.width: 1; border.color: "#232934"
                RowLayout {
                    anchors.fill: parent; anchors.leftMargin: 18; anchors.rightMargin: 18
                    spacing: 14
                    Icon { name: "heart"; size: 18; color: Theme.textFaint }
                    Column {
                        Layout.fillWidth: true
                        spacing: 3
                        Text { text: "Suggestions start once you've saved about 30 posts"
                               color: Theme.text; font.pixelSize: 13; font.family: Theme.fontFamily }
                        Text { text: "Favorite posts or add them to albums. They're based on what you keep, nothing else."
                               color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily }
                    }
                    Text { text: "12 of 30"; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily }
                    PbProgressBar { value: 0.4; Layout.preferredWidth: 140 }
                    IconButton { iconName: "x"; label: "Hide"; iconColor: Theme.textFaint; iconSize: 15
                                 implicitWidth: 28; implicitHeight: 28; Layout.rightMargin: -8 }
                }
            }
        }
        Text {
            x: 26; y: 202
            text: "Latest on Gelbooru"
            color: Theme.textMuted; font.pixelSize: 12; font.weight: Font.Medium; font.family: Theme.fontFamily
        }
    }
}
