import QtQuick
import Panbooru
import "../kit"

// Tab on an album row scopes the palette to that album: the album name stays in front of the
// query as plain text, and typed tags complete from the album's own posts. Enter opens the album
// with that search; Cmd+Enter opens it as a separate album-search view.
Item {
    id: frame
    width: 1440; height: 900
    AppFrame {
        sidebar.views: [
            { label: "kantoku", icon: "artist", color: Theme.red, active: true },
            { label: "hatsune_miku", icon: "character", color: Theme.green },
            { label: "scenery sky", icon: "search" }
        ]
        ExploreView { tileSeed: 4; search.query: "kantoku" }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim; opacity: 0.55 }
    PaletteBox {
        x: (frame.width - width) / 2; y: 110
        scope: "Wallpapers"
        query: "<font color='" + Theme.blue + "'>scenery</font> <font color='" + Theme.blue + "'>sk</font>"
        hints: [{ keys: "Enter", label: "Open album" }, { keys: "Mod+Enter", label: "As new view" },
                { keys: "Backspace", label: "Leave album" }, { keys: "Esc", label: "Close" }]
        sections: [
            { title: "", rows: [
                { cover: true, hue: 0.58, label: "Search Wallpapers for <font color='" + Theme.blue + "'>scenery sky</font>", detail: "86 posts", selected: true }
            ] },
            { title: "Tags in this album", rows: [
                { icon: "search", color: Theme.blue, label: "<font color='" + Theme.blue + "'>sky</font>", detail: "312" },
                { icon: "search", color: Theme.blue, label: "<font color='" + Theme.blue + "'>skyline</font>", detail: "41" },
                { icon: "search", color: Theme.blue, label: "<font color='" + Theme.blue + "'>sky_lantern</font>", detail: "6" }
            ] }
        ]
    }
}
