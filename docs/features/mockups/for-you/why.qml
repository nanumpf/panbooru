import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Hover state: the card lifts, its actions appear on glass, and resting on the reason line
// opens the "Why" popover with the numbers behind the suggestion.
AppFrame {
    id: frame
    Data { id: data }
    sidebar.views: data.views
    ExploreView {
        galleryTop: 594
        tileSeed: 8
        ForYouShelf {
            x: 26; y: 86
            width: parent.width - 52
            groups: data.groups({ hoverFirst: true, dismissSecond: false })
        }
        Rectangle { x: 26; y: 540; width: parent.width - 52; height: 1; color: "#1f242d" }
        Text {
            x: 26; y: 562
            text: "Latest on Gelbooru"
            color: Theme.textMuted; font.pixelSize: 12; font.weight: Font.Medium; font.family: Theme.fontFamily
        }

        // Why popover, under the reason line.
        PopupSurface {
            id: pop
            x: 18; y: 326
            width: 356
            height: body.implicitHeight + 32
            ColumnLayout {
                id: body
                x: 16; y: 16
                width: parent.width - 32
                spacing: 0
                Text {
                    textFormat: Text.StyledText
                    text: "Why <font color='#eb8492'>wlop</font>"
                    color: Theme.text; font.pixelSize: 14; font.weight: Font.DemiBold; font.family: Theme.fontFamily
                    Layout.bottomMargin: 12
                }
                Repeater {
                    model: [
                        ["Saved", "41 posts: 29 favorites, 12 in Wallpapers"],
                        ["On Gelbooru", "1,920 posts, so you kept 1 in 47"],
                        ["Compared", "38× more often than Gelbooru overall"],
                        ["Last saved", "3 days ago"],
                        ["Searched", "Never, not in Saved searches"]
                    ]
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.bottomMargin: 7
                        spacing: 12
                        Text { text: modelData[0]; color: Theme.textFaint; font.pixelSize: 12; font.family: Theme.fontFamily
                               Layout.preferredWidth: 78 }
                        Text { text: modelData[1]; color: Theme.text; font.pixelSize: 12; font.family: Theme.fontFamily
                               Layout.fillWidth: true; wrapMode: Text.Wrap }
                    }
                }
                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; Layout.topMargin: 6; Layout.bottomMargin: 12
                            color: Theme.separator }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    PbButton { text: "Not interested"; variant: "quiet"; leftPadding: 10; rightPadding: 10 }
                    Item { Layout.fillWidth: true }
                    PbButton { text: "Save search"; iconName: "saved" }
                    PbButton { text: "Open"; variant: "primary" }
                }
            }
        }
    }
}
