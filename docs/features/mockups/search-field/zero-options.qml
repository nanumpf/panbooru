import QtQuick
import Panbooru

// Close-up sheet: four ways to say "this draft matches nothing" before Search is pressed.
// The query has a typo (hatsune_mikku); Gelbooru reports 0 for the draft.
Rectangle {
    width: 1240; height: 462
    color: Theme.background
    readonly property var typo: [
        { segs: [{ s: "kantoku", c: Theme.red }] },
        { segs: [{ s: "hatsune_mikku", c: Theme.text }] },
        { segs: [{ s: "smile", c: Theme.blue }], caret: true }
    ]
    readonly property var typoWavy: [
        { segs: [{ s: "kantoku", c: Theme.red }] },
        { segs: [{ s: "hatsune_mikku", c: Theme.text }], wavy: true },
        { segs: [{ s: "smile", c: Theme.blue }], caret: true }
    ]
    Column {
        x: 26; y: 18; width: parent.width - 52
        spacing: 14
        Strip {
            title: "A  Count says it"; note: "The number slot reads No posts in the danger tint. Nothing else changes."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "pending"
                       tokens: typo; count: "No posts"; countColor: Theme.danger }
        }
        Strip {
            title: "B  Search softens"; note: "The pending fill drops to a dim outline: still clickable, no longer inviting."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "soft"
                       tokens: typo; count: "0" }
        }
        Strip {
            title: "C  Mark the culprit"; note: "A wavy underline on the tag that empties the result. Hover explains."
            FieldBar { width: parent.width; anchors.verticalCenter: parent.verticalCenter; search: "pending"
                       tokens: typoWavy; count: "0" }
        }
        Strip {
            id: d
            height: 116
            title: "D  Offer the fix"; note: "A one-row hint under the tag with the closest existing tag. Tab or click replaces it."
            FieldBar { id: dbar; width: parent.width; y: 10; search: "pending"
                       tokens: typo; count: "0" }
            PopupSurface {
                x: dbar.field.x + 14 + 56; y: dbar.y + dbar.height + 2
                width: hint.implicitWidth + 20; height: 34
                shadowStrength: 0.35
                Row {
                    id: hint
                    x: 10; anchors.verticalCenter: parent.verticalCenter
                    spacing: 8
                    Text { text: "Did you mean"; color: Theme.textMuted; font.pixelSize: 12; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: "hatsune_miku"; color: Theme.green; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                    Text { text: "1,052,310"; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
                    KeyCaps { shortcut: "Tab"; anchors.verticalCenter: parent.verticalCenter }
                }
            }
        }
    }
}
