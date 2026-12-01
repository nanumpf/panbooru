import QtQuick
import Panbooru

// Close-up: category colors inside the search field, with the token kinds labelled underneath.
Rectangle {
    width: 1100; height: 236
    color: Theme.background

    readonly property color dim: Theme.textFaint
    readonly property color meta: Theme.textMuted

    FieldBar {
        id: bar
        x: 26; y: 28; width: parent.width - 52
        count: "1,284"
        search: "pending"
        tokens: [
            { segs: [{ s: "kantoku", c: Theme.red }] },
            { segs: [{ s: "hatsune_miku", c: Theme.green }] },
            { segs: [{ s: "vocaloid", c: Theme.pink }] },
            { segs: [{ s: "highres", c: Theme.yellow }] },
            { segs: [{ s: "twintails", c: Theme.blue }] },
            { segs: [{ s: "-", c: dim }, { s: "1boy", c: Theme.blue }] },
            { segs: [{ s: "score", c: meta }, { s: ":>", c: dim }, { s: "20", c: Theme.text }] },
            { segs: [{ s: "sort", c: meta }, { s: ":", c: dim }, { s: "score", c: Theme.text }] },
            { segs: [{ s: "blue_h", c: Theme.text }], caret: true }
        ]
    }

    // Legend: one faint label under each token kind, joined by a hairline (x = token centers).
    Repeater {
        model: [
            { x: 104, label: "Artist" }, { x: 177, label: "Character" }, { x: 251, label: "Copyright" },
            { x: 304, label: "Metadata" }, { x: 357, label: "General" }, { x: 404, label: "Excluded" },
            { x: 450, label: "Meta-tag" }, { x: 517, label: "Meta-tag" }, { x: 580, label: "Typing: plain until known" }
        ]
        Item {
            required property var modelData
            required property int index
            readonly property real drop: index >= 7 ? (index === 7 ? 22 : 52) : 22 + (index % 2) * 30
            x: modelData.x; y: bar.y + 50
            Rectangle { x: 0; y: 0; width: 1; height: parent.drop - 3; color: "#2a303b" }
            Text {
                x: -implicitWidth / 2; y: parent.drop
                text: modelData.label; color: Theme.textMuted
                font.pixelSize: 11; font.family: Theme.fontFamily
            }
        }
    }

    Text {
        x: 26; y: 186
        width: parent.width - 52
        text: "Plain text, no pills. Category color on the tag; the exclusion minus and meta-tag operators are faint, the meta-tag key muted, its value plain. Tags not yet looked up stay plain text until their category is known."
        wrapMode: Text.WordWrap
        color: Theme.textFaint
        font.pixelSize: 12; font.family: Theme.fontFamily
    }
}
