import QtQuick
import Panbooru
import "../kit"

// Main surface: a blank New search view shows the For you shelf above the latest posts.
AppFrame {
    id: frame
    Data { id: data }
    sidebar.views: data.views
    ExploreView {
        id: ex
        galleryTop: 594
        tileSeed: 8
        ForYouShelf {
            x: 26; y: 86
            width: parent.width - 52
            groups: data.groups({})
        }
        Rectangle { x: 26; y: 540; width: parent.width - 52; height: 1; color: "#1f242d" }
        Text {
            x: 26; y: 562
            text: "Latest on Gelbooru"
            color: Theme.textMuted; font.pixelSize: 12; font.weight: Font.Medium; font.family: Theme.fontFamily
        }
    }
}
