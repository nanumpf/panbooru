import QtQuick
import Panbooru
import "../kit"

// Explore, sort popover open: loaded results arranged by hue.
AppFrame {
    id: frame
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search", active: true }
    ]
    function hueTiles(n) {
        const out = [];
        const aspects = [0.75, 1.33, 1.0, 0.66, 1.5, 0.8, 1.78, 1.0, 0.7, 1.33];
        for (let i = 0; i < n; ++i)
            out.push({ a: aspects[(i * 7) % aspects.length], hue: (i / n) * 0.92, seed: 20 + i,
                       light: 0.42 + 0.08 * Math.sin(i * 1.7), sat: 0.5 });
        return out;
    }
    ExploreView {
        id: ex
        search.query: "scenery sky"
        gallery.tiles: frame.hueTiles(34)
        SortPopover {
            x: ex.width - width - 12
            y: ex.search.y + ex.search.height + 6
            explore: true
            arrange: "Hue"
        }
    }
}
