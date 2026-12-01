import QtQuick
import Panbooru
import "../kit"

// Variant of kit/MockGallery.qml: tiles with `blurred: true` render as BlurTile (`peek` too).
// Justified gallery rows built from `tiles`: [{a: aspect, hue, seed, light?, favorite?, selected?, video?}].
// Rows are filled to `width` at about `rowHeight`; the last row is left unfilled (spec F11).
Item {
    id: root
    property var tiles: []
    property real rowHeight: Theme.rowHeight
    property real gap: Theme.thumbnailGap
    property Component overlay: null   // optional per-tile overlay, gets `tile` and `index`
    readonly property var rows: {
        const out = []; let cur = [], sum = 0;
        for (let i = 0; i < tiles.length; ++i) {
            cur.push(i); sum += tiles[i].a;
            const w = sum * rowHeight + gap * (cur.length - 1);
            if (w >= width) { out.push({ items: cur, h: (width - gap * (cur.length - 1)) / sum }); cur = []; sum = 0; }
        }
        if (cur.length) out.push({ items: cur, h: rowHeight });
        return out;
    }
    implicitHeight: col.implicitHeight
    Column {
        id: col
        width: root.width
        spacing: root.gap
        Repeater {
            model: root.rows
            Row {
                id: rowItem
                required property var modelData
                readonly property real rowH: modelData.h
                spacing: root.gap
                Repeater {
                    model: rowItem.modelData.items
                    Item {
                        required property var modelData
                        readonly property var t: root.tiles[modelData]
                        width: t.a * rowItem.rowH
                        height: rowItem.rowH
                        Tile {
                            visible: !parent.t.blurred
                            anchors.fill: parent
                            hue: parent.t.hue; seed: parent.t.seed; light: parent.t.light !== undefined ? parent.t.light : 0.45
                            favorite: !!parent.t.favorite; selected: !!parent.t.selected; video: !!parent.t.video
                        }
                        BlurTile {
                            visible: !!parent.t.blurred
                            anchors.fill: parent
                            hue: parent.t.hue; seed: parent.t.seed; peek: !!parent.t.peek
                        }
                    }
                }
            }
        }
    }
    /// Deterministic sample tiles.
    function sample(n, seed) {
        const out = [];
        for (let i = 0; i < n; ++i) {
            const r = Math.abs(Math.sin((seed || 1) * 31.7 + i * 7.3));
            out.push({ a: [0.66, 0.75, 1.0, 1.33, 1.5, 0.8, 1.78][Math.floor(r * 7) % 7],
                       hue: (r * 3.1 + i * 0.137) % 1, seed: i + (seed || 1) * 50,
                       light: 0.35 + (r * 0.3) });
        }
        return out;
    }
}
