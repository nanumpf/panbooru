import QtQuick
import Panbooru
import "../kit"

// Cmd+K inside the viewer: "This post" actions lead, then searches from the post's own tags,
// then the usual recents. Same opaque popup surface as everywhere else; no glass for text lists.
Item {
    id: frame
    width: 1440; height: 900
    ViewerFrame { hue: 0.32; seed: 21; aspect: 0.7 }
    Rectangle { anchors.fill: parent; color: Theme.scrim; opacity: 0.45 }
    PaletteBox {
        x: (frame.width - width) / 2; y: 110
        hints: [{ keys: "Enter", label: "Run" }, { keys: "Mod+Enter", label: "Tag in background view" }, { keys: "Esc", label: "Close" }]
        sections: [
            { title: "This post", rows: [
                { icon: "heart", label: "Favorite", keys: "W", selected: true },
                { icon: "book-image", label: "Add to album…", keys: "S" },
                { icon: "book-image", label: "Add to Wallpapers", detail: "Target album" },
                { icon: "download", label: "Download original" },
                { icon: "external", label: "Copy Gelbooru link" }
            ] },
            { title: "Search from this post", rows: [
                { icon: "artist", color: Theme.red, label: "<font color='" + Theme.red + "'>kantoku</font>", detail: "2,301" },
                { icon: "character", color: Theme.green, label: "<font color='" + Theme.green + "'>hatsune_miku</font>", detail: "1,052,310" }
            ] },
            { title: "Viewer", rows: [
                { icon: "full", label: "Fullscreen", keys: "F" },
                { icon: "panel", label: "Details", keys: "I" }
            ] }
        ]
    }
}
