import QtQuick
import Panbooru

// Gelbooru notes (translations) over the artwork: an outlined box per note, placed in the image box
// the zoom controller gives (so boxes follow zoom and pan), and the note's text in a bubble while
// the pointer is over its box. On touch a tap pins a bubble until the next tap.
// Boxes take no presses: drag, pinch and double-click still reach the stage underneath.
Item {
    id: root

    /// [{id, x, y, width, height, body}] in original-image pixels.
    property var notes: []
    /// The post's size in pixels (the notes' coordinate space).
    property real postWidth: 1
    property real postHeight: 1
    /// The displayed image box in this item's coordinates.
    property real imageLeft: 0
    property real imageTop: 0
    property real imageWidth: 1
    property real imageHeight: 1
    /// Room the bubble keeps clear of: the band the viewer controls take at the top (0 while they
    /// are hidden) and the open details panel on the right.
    property real topInset: 0
    property real rightInset: 0

    property int hoveredIndex: -1
    property int pinnedIndex: -1
    readonly property int activeIndex: hoveredIndex >= 0 ? hoveredIndex : pinnedIndex
    readonly property real scaleX: imageWidth / Math.max(postWidth, 1)
    readonly property real scaleY: imageHeight / Math.max(postHeight, 1)

    onNotesChanged: { hoveredIndex = -1; pinnedIndex = -1; }

    function boxOf(note) {
        const left = Math.max(imageLeft, imageLeft + note.x * scaleX);
        const top = Math.max(imageTop, imageTop + note.y * scaleY);
        const right = Math.min(imageLeft + imageWidth, imageLeft + (note.x + note.width) * scaleX);
        const bottom = Math.min(imageTop + imageHeight, imageTop + (note.y + note.height) * scaleY);
        return { x: left, y: top, width: Math.max(0, right - left), height: Math.max(0, bottom - top) };
    }

    /// Index of the topmost note box at `point` (this item's coordinates), or -1.
    function indexAt(point) {
        for (let i = notes.length - 1; i >= 0; --i) {
            const b = boxOf(notes[i]);
            if (point.x >= b.x && point.x <= b.x + b.width && point.y >= b.y && point.y <= b.y + b.height)
                return i;
        }
        return -1;
    }

    // Touch: a tap on a box pins its bubble (again on the same box closes it); a tap outside
    // every box drops it. One handler, so a box tap is never undone by the "outside" case.
    TapHandler {
        acceptedDevices: PointerDevice.TouchScreen
        grabPermissions: PointerHandler.TakeOverForbidden
        gesturePolicy: TapHandler.DragThreshold
        onTapped: eventPoint => {
            const i = root.indexAt(eventPoint.position);
            root.pinnedIndex = i === root.pinnedIndex ? -1 : i;
        }
    }

    Repeater {
        model: root.notes
        delegate: Item {
            id: box
            required property var modelData
            required property int index
            readonly property var rect: root.boxOf(modelData)
            readonly property bool active: root.activeIndex === index
            x: rect.x
            y: rect.y
            width: rect.width
            height: rect.height
            visible: width > 0 && height > 0

            // Fades in when the notes arrive instead of popping in.
            opacity: 0
            NumberAnimation on opacity {
                from: 0; to: 1; duration: Theme.fastMs; easing.type: Easing.OutCubic
            }

            // Two-tone outline (dark outside, light inside) so the box reads on bright and dark
            // artwork alike; the hovered box's inner line takes the accent, tying it to its bubble.
            Rectangle {
                anchors.fill: parent
                radius: 4
                color: "transparent"
                border.width: 1
                border.color: box.active ? "#b3000000" : "#80000000"
                Behavior on border.color { ColorAnimation { duration: Theme.hoverMs } }
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                radius: 3
                color: box.active ? "#1fbcc9e4" : "#12ffffff"
                border.width: box.active ? 2 : 1
                border.color: box.active ? Theme.accent : "#d9ffffff"
                Behavior on color { ColorAnimation { duration: Theme.hoverMs } }
                Behavior on border.color { ColorAnimation { duration: Theme.hoverMs } }
            }
            HoverHandler {
                onHoveredChanged: {
                    if (hovered)
                        root.hoveredIndex = box.index;
                    else if (root.hoveredIndex === box.index)
                        root.hoveredIndex = -1;
                }
            }
        }
    }

    // The note's text: a lightly darkened see-through card beside its box. It fades and slides
    // out from the box's side; moving to another note dips it briefly and swaps the text.
    onActiveIndexChanged: {
        const next = activeIndex >= 0 && activeIndex < notes.length ? notes[activeIndex] : null;
        if (!next) {
            bubble.shown = false;
            return;
        }
        if (bubble.shown && bubble.note !== null && bubble.note !== next) {
            bubble.pending = next;
            swap.restart();
        } else {
            swap.stop();
            bubble.note = next;
        }
        bubble.shown = true;
    }
    Timer {
        id: swap
        interval: Theme.hoverMs
        onTriggered: {
            bubble.note = bubble.pending;
            bubble.pending = null;
        }
    }

    Rectangle {
        id: bubble
        property var note: null
        property var pending: null
        property bool shown: false
        readonly property bool swapping: swap.running
        readonly property alias label: label
        readonly property var noteBox: note ? root.boxOf(note) : ({ x: 0, y: 0, width: 0, height: 0 })
        readonly property var place: note
            ? ViewerLogic.noteBubble(noteBox, width, height, root.width, root.height,
                                     root.topInset, root.rightInset)
            : ({ x: 0, y: 0 })
        /// The bubble sits right of its box (slides in from the left) or left of it.
        readonly property bool onRight: place.x >= noteBox.x

        opacity: shown && !swapping ? 1 : 0
        visible: shown || opacity > 0
        Behavior on opacity {
            NumberAnimation {
                duration: bubble.shown && !bubble.swapping ? Theme.fastMs : Theme.hoverMs
                easing.type: Easing.OutCubic
            }
        }
        transform: Translate {
            x: bubble.shown && !bubble.swapping ? 0 : (bubble.onRight ? -4 : 4)
            Behavior on x { NumberAnimation { duration: Theme.fastMs; easing.type: Easing.OutCubic } }
        }

        x: place.x
        y: place.y
        width: label.width + 24
        height: label.height + 18
        radius: 10
        color: "#8c0b0d11"
        border.width: 1
        border.color: "#26ffffff"

        Text {
            id: label
            x: 12
            y: 9
            width: Math.min(implicitWidth, 300)
            text: bubble.note ? ViewerLogic.noteText(bubble.note.body) : ""
            textFormat: Text.StyledText
            wrapMode: Text.Wrap
            color: Theme.text
            // A soft dark edge under the glyphs keeps them legible on bright art behind the tint.
            style: Text.Raised
            styleColor: "#99000000"
            font.family: Theme.fontFamily
            font.pixelSize: 14
            lineHeight: 1.3
        }
    }
}
