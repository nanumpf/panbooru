import QtQuick
import Panbooru
import "../kit"

// Recommendation (A): indent at rest, hairlines while hovering a family, the view menu with
// the lineage close actions and the stale-views submenu.
Rectangle {
    id: page
    width: 1440; height: 900
    color: Theme.background

    FullSidebar {
        id: side
        rows: [
            { label: "scenery sky" },
            { label: "kantoku", icon: "artist", tint: Theme.red, active: true, lines: true, stem: true, family: true },
            { label: "hatsune miku", icon: "character", tint: Theme.green, depth: 1, lines: true, hovered: true, stem: true },
            { label: "vocaloid", tint: Theme.pink, depth: 2, lines: true, last: true, pass: [0], family: true },
            { label: "school uniform", depth: 1, lines: true, last: true, family: true },
            { label: "1girl solo" },
            { label: "wlop", icon: "artist", tint: Theme.red },
            { label: "night city", depth: 1 },
            { label: "ponytail" },
            { label: "long hair", depth: 1 },
            { label: "blue sky cloud" }
        ]
    }
    Item {
        x: side.width; width: parent.width - x; height: parent.height
        clip: true
        ExploreView { search.query: "kantoku"; tileSeed: 5 }
    }
    MenuMock {
        id: menu
        x: 160; y: side.listY + 2 * 35 + 22
        items: [
            { label: "Save search", icon: "saved" },
            { label: "Duplicate in new view", icon: "plus" },
            { label: "Close view", icon: "x", shortcut: "Shift+W", separator: true },
            { label: "Close branch", icon: "x", detail: "2 views" },
            { label: "Close others", icon: "x" },
            { label: "Close stale views", icon: "calendar", submenu: true, hot: true }
        ]
    }
    MenuMock {
        x: menu.x + menu.width - 4; y: menu.y + menu.height - 44 - 6
        minWidth: 230
        items: [
            { label: "Not opened today", detail: "9" },
            { label: "Not opened in 3 days", detail: "5", hot: true },
            { label: "Not opened in a week", detail: "2" }
        ]
    }
}
