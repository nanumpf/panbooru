import QtQuick
import Panbooru

// Right after pasting a list from Gelbooru's own blacklist ("gore", "blood guro", "feet socks",
// "-comic"): every term is on its own line, and a note says lines were split, with Undo, because
// "blood guro" meant "posts with both" there and now hides each tag on its own.
EditorDialog {
    Tok { id: k }
    caretLine: 5
    note: "Split 2 lines into 4 tags"
    lines: [
        { t: k.g("gore") },
        { t: k.g("blood") },
        { t: k.g("guro") },
        { t: k.g("feet") },
        { t: k.g("socks") },
        { t: k.neg(k.g("comic")), error: "Ignored: no exceptions" }
    ]
}
