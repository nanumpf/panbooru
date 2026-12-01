import QtQuick
import Panbooru
import "../kit"

// Recommended: count reads "No posts" (A) and the culprit tag gets a wavy underline (C); hovering
// it explains and offers the closest tag (D folded into the tooltip). The gallery keeps showing
// the applied search; nothing pops up on its own.
AppFrame {
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red, active: true },
        { label: "scenery sky", icon: "search" },
        { label: "landscape", icon: "search" }
    ]
    Item {
        anchors.fill: parent
        MockGallery { x: 14; y: 74; width: parent.width - 28; tiles: sample(40, 9) }
        FieldBar {
            id: bar
            x: 26; y: 16; width: parent.width - 52
            search: "pending"
            count: "No posts"; countColor: Theme.danger
            tokens: [
                { segs: [{ s: "kantoku", c: Theme.red }] },
                { segs: [{ s: "hatsune_mikku", c: Theme.text }], wavy: true },
                { segs: [{ s: "smile", c: Theme.blue }], caret: true }
            ]
        }
        // Pointer over hatsune_mikku.
        Tip {
            x: bar.field.x + bar.x + 76; y: bar.y + bar.height + 4
            segs: [{ s: "No tag hatsune_mikku.", c: Theme.text }, { s: "Did you mean", c: Theme.textMuted },
                   { s: "hatsune_miku", c: Theme.green }]
            shortcut: ""
        }
        // Mouse pointer (arrow) drawn as a small triangle.
        Canvas {
            x: bar.x + bar.field.x + 112; y: bar.y + 22; width: 14; height: 20
            onPaint: { const c = getContext("2d"); c.reset(); c.fillStyle = "#ffffff"; c.strokeStyle = "#000000"; c.lineWidth = 1;
                       c.beginPath(); c.moveTo(1,1); c.lineTo(1,16); c.lineTo(5,12); c.lineTo(8,19); c.lineTo(10,18); c.lineTo(7,11); c.lineTo(12,11); c.closePath(); c.fill(); c.stroke(); }
        }
    }
}
