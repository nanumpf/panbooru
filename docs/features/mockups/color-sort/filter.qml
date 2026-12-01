import QtQuick
import Panbooru
import "../kit"

// Favorites filtered to blue, sorted by hue: the popover is open, the active color shows as a
// swatch inside the search field.
AppFrame {
    id: frame
    sidebar.page: "favorites"
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    function tiles(n) {
        const out = [];
        const aspects = [0.75, 1.33, 1.0, 1.5, 0.66, 1.0, 1.78, 0.8, 0.7, 1.33];
        for (let i = 0; i < n; ++i)
            out.push({ a: aspects[(i * 7) % aspects.length], hue: 0.52 + (i / n) * 0.14, seed: 120 + i,
                       light: 0.36 + 0.14 * Math.abs(Math.sin(i * 1.3)), sat: 0.42 + 0.12 * Math.sin(i) });
        return out;
    }
    CollectionPage {
        id: pg
        search.query: "1girl"
        search.trailing: Component {
            Rectangle {
                width: 52; height: 26; radius: 13
                color: Theme.buttonBg
                Rectangle { x: 6; anchors.verticalCenter: parent.verticalCenter; width: 14; height: 14; radius: 7
                            color: Qt.hsla(0.60, 0.58, 0.60, 1); border.width: 1; border.color: "#26ffffff" }
                Icon { x: 28; anchors.verticalCenter: parent.verticalCenter; name: "x"; size: 13; color: Theme.textMuted }
            }
        }
        gallery.tiles: frame.tiles(30)
        SortPopover {
            x: pg.width - width - 12
            y: pg.search.y + pg.search.height + 6
            explore: false
            sorts: ["Date added", "Newest", "Oldest", "Highest score", "Random", "Hue", "Brightness"]
            sort: "Hue"
            swatch: 5
        }
    }
}
