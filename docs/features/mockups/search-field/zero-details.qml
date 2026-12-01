import QtQuick
import Panbooru

// Close-up sheet for the recommended treatment: fixing a typo from the autocomplete, and a
// conflict where every tag exists but one empties the combination.
Rectangle {
    width: 1240; height: 384
    color: Theme.background
    Column {
        x: 26; y: 18; width: parent.width - 52
        spacing: 14
        Strip {
            height: 210
            labelTop: true
            title: "Caret back in the tag"
            note: "Autocomplete opens on its own for the underlined tag; the closest existing tag is the first row, marked Did you mean."
            FieldBar {
                id: a; width: parent.width; y: 10; search: "pending"
                count: "No posts"; countColor: Theme.danger
                tokens: [
                    { segs: [{ s: "kantoku", c: Theme.red }] },
                    { segs: [{ s: "hatsune_mikku", c: Theme.text }], wavy: true, caret: true, trailingSpace: true },
                    { segs: [{ s: "smile", c: Theme.blue }] }
                ]
            }
            PopupSurface {
                x: a.field.x; y: a.y + a.height + 4
                width: a.field.width; height: col.height + 12
                Column {
                    id: col
                    x: 6; y: 6; width: parent.width - 12
                    Repeater {
                        model: [
                            { n: "hatsune miku", c: Theme.green, k: "1,052,310", hint: "Did you mean" },
                            { n: "hatsune miku (append)", c: Theme.green, k: "6,204", hint: "" },
                            { n: "hatsune miku (cosplay)", c: Theme.blue, k: "4,118", hint: "" }
                        ]
                        Rectangle {
                            required property var modelData
                            width: col.width; height: 32; radius: Theme.radiusMenuItem
                            color: "transparent"
                            Row {
                                x: 10; anchors.verticalCenter: parent.verticalCenter; spacing: 10
                                Text { text: modelData.n; color: modelData.c; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                                Text { text: modelData.hint; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily
                                       anchors.verticalCenter: parent.verticalCenter }
                            }
                            Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                                   text: modelData.k; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                        }
                    }
                }
            }
        }
        Strip {
            height: 120
            labelTop: true
            title: "Conflict"
            note: "Each tag exists, but one leaves nothing. Hover shows what dropping it would give."
            FieldBar {
                id: b; width: parent.width; y: 10; search: "pending"
                count: "No posts"; countColor: Theme.danger
                tokens: [
                    { segs: [{ s: "kantoku", c: Theme.red }] },
                    { segs: [{ s: "hatsune_miku", c: Theme.green }] },
                    { segs: [{ s: "animated", c: Theme.yellow }], wavy: true },
                    { segs: [{ s: "smile", c: Theme.blue }], caret: true }
                ]
            }
            Tip {
                x: b.field.x + 14 + 150; y: b.y + b.height + 4
                segs: [{ s: "No posts together.", c: Theme.text }, { s: "Without animated:", c: Theme.textMuted },
                       { s: "412", c: Theme.text }]
            }
        }
    }
}
