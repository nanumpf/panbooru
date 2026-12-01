import QtQuick
import Panbooru
import "../kit"

// Typing "miku": fuzzy matches across views, albums, saved searches and settings, best first,
// with the "New search for …" fallback always last. Matched characters are brighter.
Item {
    id: frame
    width: 1440; height: 900
    readonly property string m: "<font color='#f4f5fa'><b>"
    readonly property string e: "</b></font>"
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
        query: "miku"
        hints: [{ keys: "Enter", label: "Open" }, { keys: "Mod+Enter", label: "In new view" },
                { keys: "Tab", label: "Search in album" }, { keys: "Esc", label: "Close" }]
        sections: [
            { title: "Views", rows: [
                { icon: "character", color: Theme.green, label: "hatsune_" + m + "miku" + e, detail: "1,052,310", selected: true },
                { icon: "search", label: "vocaloid " + m + "miku" + e + "_(append)", detail: "Closed 2 h ago · reopen" }
            ] },
            { title: "Albums", rows: [
                { cover: true, hue: 0.45, label: m + "Miku" + e + " sketches", detail: "214" }
            ] },
            { title: "Saved searches", rows: [
                { icon: "character", color: Theme.green, label: "hatsune_" + m + "miku" + e + " rating:general", detail: "Character" }
            ] },
            { title: "", rows: [
                { icon: "plus", label: "New search for <font color='" + Theme.green + "'>hatsune_miku</font>", detail: "Top tag for miku" }
            ] }
        ]
    }
}
