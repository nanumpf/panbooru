import QtQuick
import Panbooru
import "../kit"

// ">" narrows the palette to actions (typing words works without it; the prefix only filters).
// Grouped by where they act, each with its shortcut when it has one. Album gallery context.
Item {
    id: frame
    width: 1440; height: 900
    AppFrame {
        sidebar.views: [
            { label: "kantoku", icon: "artist", color: Theme.red },
            { label: "hatsune_miku", icon: "character", color: Theme.green },
            { label: "scenery sky", icon: "search" }
        ]
        sidebar.albums: [ { label: "Wallpapers", hue: 0.58, active: true }, { label: "Sketches", hue: 0.08 } ]
        ExploreView { tileSeed: 8; search.query: "" }
    }
    Rectangle { anchors.fill: parent; color: Theme.scrim; opacity: 0.55 }
    PaletteBox {
        x: (frame.width - width) / 2; y: 90
        query: "<font color='" + Theme.textFaint + "'>&gt;</font> "
        placeholder: ""
        hints: [{ keys: "Enter", label: "Run" }, { keys: "Backspace", label: "All results" }, { keys: "Esc", label: "Close" }]
        sections: [
            { title: "This album", rows: [
                { icon: "shuffle", label: "Shuffle album", detail: "Wallpapers", selected: true },
                { icon: "download", label: "Export album…" },
                { icon: "pin", label: "Unpin album" }
            ] },
            { title: "Views", rows: [
                { icon: "plus", label: "New search", keys: "Mod+T" },
                { icon: "retry", label: "Reopen closed view", detail: "landscape night", keys: "Shift+T" },
                { icon: "x", label: "Close view", keys: "Shift+W" },
                { icon: "x", label: "Close other views", detail: "3 views" },
                { icon: "panel", label: "Hide sidebar", keys: "Mod+\\" }
            ] },
            { title: "Library", rows: [
                { icon: "retry", label: "Retry failed downloads", detail: "4 failed" },
                { icon: "up", label: "Back up now", detail: "Last: yesterday" },
                { icon: "shield", label: "Switch to safe workspace" },
                { icon: "log-out", label: "Switch workspace…" }
            ] }
        ]
    }
}
