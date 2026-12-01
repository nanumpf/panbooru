import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// Close-up: every state of the Similar card and of the description explanation line.
Rectangle {
    width: 1440; height: 780
    color: Theme.background
    component Caption: Text { color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily; font.letterSpacing: 0.4 }
    Item {
        x: 40; y: 32; width: 1360; height: 340
        Rectangle { anchors.fill: parent; radius: 18; color: "#14181f" }
        Art { anchors.fill: parent; hue: 0.62; seed: 3; light: 0.22; opacity: 0.5 }
        Row {
            x: 24; y: 24; spacing: 22
            Repeater {
                model: [
                    { c: "LOADING", s: "loading", n: "" },
                    { c: "STILL INDEXING", s: "ready", n: "Library still indexing: 8,412 of 12,960" },
                    { c: "THIS IMAGE NOT INDEXED YET", s: "none", n: "This image is next in the index. Similar images appear in a moment." },
                    { c: "NOTHING CLOSE", s: "none", n: "Nothing close in your library." },
                    { c: "VISUAL SEARCH OFF", s: "off", n: "Turn on visual search in Settings to see similar images." }
                ]
                Column {
                    required property var modelData
                    spacing: 8
                    Caption { text: modelData.c; color: "#b0b7c4" }
                    SimilarCard {
                        width: 250
                        state: modelData.s
                        note: modelData.n
                        total: 31
                        tiles: [ { hue: 0.61, seed: 31 }, { hue: 0.58, seed: 12 }, { hue: 0.64, seed: 44 },
                                 { hue: 0.6, seed: 9 }, { hue: 0.57, seed: 71 }, { hue: 0.66, seed: 23 } ]
                        Spinner { visible: modelData.s === "loading"; anchors.centerIn: parent; size: 22 }
                    }
                }
            }
        }
    }
    Column {
        x: 40; y: 404; width: 1360
        spacing: 22
        Repeater {
            model: [
                { c: "DESCRIPTION, LIBRARY PARTLY INDEXED", t: "Closest to “rainy street at night” first. 8,412 of 12,960 images are indexed; the rest are added as indexing goes on.", col: Theme.textMuted },
                { c: "DESCRIPTION, NO STRONG MATCH", t: "Nothing matches “rainy street at night” closely. Showing the nearest 40.", col: Theme.textMuted },
                { c: "TAGS THAT DO NOT EXIST, MULTI-WORD", t: "No posts have the tags rainy, street, at, night. <font color='" + Theme.blue + "'>Search by description instead</font>", col: Theme.textMuted },
                { c: "MODEL COULD NOT LOAD", t: "Visual search is unavailable: the model file is damaged. <font color='" + Theme.blue + "'>Download again</font>", col: Theme.danger },
                { c: "FIND BY IMAGE, UNSUPPORTED FILE", t: "That file is not an image Panbooru can read (PNG, JPEG, WebP, GIF, AVIF).", col: Theme.danger }
            ]
            Column {
                required property var modelData
                spacing: 6
                Caption { text: modelData.c }
                Text { text: modelData.t; textFormat: Text.StyledText; color: modelData.col
                       font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            }
        }
    }
}
