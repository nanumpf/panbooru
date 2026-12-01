import QtQuick
import Panbooru
import "../kit"

// Cmd+K from an exploration gallery, nothing typed: recents first, then a few actions for here.
Item {
    id: frame
    width: 1440; height: 900
    AppFrame {
        sidebar.views: [
            { label: "kantoku", icon: "artist", color: Theme.red, active: true },
            { label: "hatsune_miku", icon: "character", color: Theme.green },
            { label: "scenery sky", icon: "search" },
            { label: "landscape", icon: "search" },
            { label: "touhou", icon: "search", color: Theme.pink }
        ]
        ExploreView { tileSeed: 4; search.query: "kantoku" }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim; opacity: 0.55 }
    PaletteBox {
        x: (frame.width - width) / 2; y: 110
        sections: [
            { title: "Recent", rows: [
                { icon: "character", color: Theme.green, label: "hatsune_miku", detail: "View", selected: true },
                { cover: true, hue: 0.58, label: "Wallpapers", detail: "Album · 1,204" },
                { icon: "saved", color: Theme.blue, label: "scenery sky rating:general", detail: "Saved search" },
                { icon: "heart", label: "Favorites", detail: "3,812" },
                { icon: "settings", label: "Settings › Keyboard shortcuts" }
            ] },
            { title: "Actions", rows: [
                { icon: "plus", label: "New search", keys: "Mod+T" },
                { icon: "retry", label: "Reopen closed view", detail: "landscape night", keys: "Shift+T" },
                { icon: "x", label: "Close view", keys: "Shift+W" }
            ] }
        ]
    }
}
