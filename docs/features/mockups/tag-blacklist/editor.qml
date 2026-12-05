import QtQuick
import Panbooru

// The blacklist editor (here the global list): plain text, one tag or rating per line, colored
// like the search field, with the search field's autocomplete. Space starts a new line, so lines
// hold one term; a "-tag" line is underlined red and ignored, an alias or unknown tag gets a faint underline.
EditorDialog {
    id: root
    Tok { id: k }
    caretLine: 8
    lines: [
        { t: k.faint("# body horror") },
        { t: k.g("gore") },
        { t: k.g("blood") },
        { t: k.neg(k.g("comic")), error: "Ignored: no exceptions" },
        { t: k.a("artist_name") },
        { t: k.m("photo_(medium)") },
        { t: k.g("on_knees"), alias: "kneeling" },
        { t: k.g("tentcles"), unknown: true },
        { t: k.g("insec") }
    ]

    // autocomplete under the caret line (same look as the search field's suggestions)
    PopupSurface {
        x: root.dialog.x + 26 + 14 + 30
        y: root.dialog.y + 26 + 64 + 10 + 9 * 26 + 6
        width: 290; height: sug.implicitHeight + 12
        radius: 12
        Column {
            id: sug
            x: 6; y: 6; width: parent.width - 12
            Repeater {
                model: [ { n: "insect", c: "120,331" }, { n: "insect_girl", c: "8,211" }, { n: "insect_wings", c: "22,108" }, { n: "insects", c: "1,402" } ]
                Rectangle {
                    required property var modelData
                    required property int index
                    width: sug.width; height: 32; radius: Theme.radiusMenuItem
                    color: index === 0 ? Theme.popupActive : "transparent"
                    Text { x: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.n; color: Theme.blue; font.pixelSize: 13 }
                    Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.c; color: Theme.textFaint; font.pixelSize: 11 }
                }
            }
        }
    }
}
