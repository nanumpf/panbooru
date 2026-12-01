import QtQuick
import Panbooru

// Shared sample suggestions for the For you mockups (generic tags, placeholder art).
QtObject {
    readonly property string r: "#eb8492"
    readonly property string g: "#99c8a3"
    readonly property string b: "#8fb5e5"
    readonly property string p: "#dcb0cf"
    function t(c, s) { return "<font color='" + c + "'>" + s + "</font>"; }

    readonly property var views: [
        { label: "New search", icon: "search", active: true },
        { label: "kantoku", icon: "artist", color: Theme.red },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]

    function groups(opts) {
        const o = opts || {};
        return [
            { label: "Artists", icon: "artist", color: Theme.red, items: [
                { title: t(r, "wlop"), reason: "You've saved 41 posts by wlop", hue: 0.58, seed: 3,
                  hovered: !!o.hoverFirst },
                { title: t(r, "mika_pikazo"), reason: "You've saved 23 posts by mika_pikazo", hue: 0.9, seed: 9,
                  dismissed: !!o.dismissSecond, dismissedText: "Won't suggest mika_pikazo again" } ] },
            { label: "Characters", icon: "character", color: Theme.green, items: [
                { title: t(g, "frieren"), reason: "In 27 saved posts, never searched", hue: 0.36, seed: 5 },
                { title: t(g, "rem_(re:zero)"), reason: "You've saved 19 posts with rem_(re:zero)", hue: 0.64, seed: 12,
                  loading: !!o.loading } ] },
            { label: "Tag combinations", icon: "search", color: Theme.blue, items: [
                { title: t(b, "scenery") + " " + t(b, "night_sky"), reason: "Together in 23 saved posts", hue: 0.67, seed: 7 },
                { title: t(b, "cityscape") + " " + t(b, "rain"), reason: "Together in 14 saved posts", hue: 0.55, seed: 15,
                  loading: !!o.loading } ] },
            { label: "From your albums", icon: "book-image", color: Theme.textMuted, items: [
                { title: t(b, "landscape") + " " + t(b, "wide_shot"), reason: "Like Wallpapers: 22 of its 64 posts", hue: 0.47, seed: 21 },
                { title: t(b, "monochrome") + " " + t(b, "sketch"), reason: "Like Sketches: 31 of its 48 posts", hue: 0.08, seed: 4, sat: 0.1 } ] }
        ];
    }
}
