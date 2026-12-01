import QtQuick
import Panbooru
import "../kit"

// Favorites sorted by Brightness (whole library, from stored swatches): dark to light.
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
        const aspects = [1.33, 0.75, 1.0, 1.5, 0.66, 1.78, 0.8, 1.0, 1.33, 0.7];
        for (let i = 0; i < n; ++i) {
            const t = i / (n - 1);
            out.push({ a: aspects[(i * 3) % aspects.length], hue: (0.55 + Math.sin(i * 2.3) * 0.25 + 1) % 1,
                       seed: 70 + i, light: 0.14 + t * 0.56, sat: 0.22 + 0.2 * Math.abs(Math.sin(i)) });
        }
        return out;
    }
    CollectionPage {
        search.query: ""
        search.sortActive: false
        gallery.tiles: frame.tiles(34)
    }
}
