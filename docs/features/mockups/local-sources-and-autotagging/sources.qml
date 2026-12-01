import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// More than one source: a quiet source name at the start of the search field opens the source
// list; sidebar views from other sources carry the source's name.
Frame {
    id: frame
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green, active: true, source: "Danbooru" },
        { label: "scenery sky", icon: "search" },
        { label: "fox", icon: "search", source: "e621" }
    ]

    ExploreView {
        id: ex
        tileSeed: 21
        search.richQuery: "<font color='" + Theme.textMuted + "'>Danbooru</font>&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;<font color='" + Theme.green + "'>hatsune_miku</font> 1girl"
        search.focused: true

        // The source name inside the field: text and a hairline divider (drawn over the field).
        Item {
            x: ex.search.x + 40 + 14; y: ex.search.y
            width: 96; height: 44
            Rectangle { x: 78; anchors.verticalCenter: parent.verticalCenter; width: 1; height: 18; color: Theme.separator }
        }

        PopupSurface {
            x: ex.search.x + 40 + 2; y: ex.search.y + 46
            width: 248
            height: menu.implicitHeight + 12
            Column {
                id: menu
                x: 6; y: 6
                width: parent.width - 12
                spacing: 1
                Repeater {
                    model: [
                        { n: "Gelbooru", d: "" },
                        { n: "Danbooru", d: "2 tags without a key", on: true },
                        { n: "Safebooru", d: "" },
                        { n: "Yande.re", d: "" },
                        { n: "e621", d: "Needs a key", off: true }
                    ]
                    Rectangle {
                        required property var modelData
                        width: menu.width; height: 32; radius: Theme.radiusMenuItem
                        color: modelData.on ? Theme.popupActive : "transparent"
                        Icon { x: 9; anchors.verticalCenter: parent.verticalCenter; name: "check"; size: 14; color: Theme.text; visible: !!parent.modelData.on }
                        Text { x: 32; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData.n
                               color: parent.modelData.off ? Theme.textFaint : Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                               text: parent.modelData.d; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                    }
                }
                Rectangle { width: menu.width; height: 1; color: Theme.separator; opacity: 0.7 }
                Item { width: menu.width; height: 6 }
                Text { x: 10; width: menu.width - 20; text: "A view keeps its source. Tags open in the same source."; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily; wrapMode: Text.Wrap; bottomPadding: 6 }
            }
        }
    }
}
