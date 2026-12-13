import QtQuick
import Panbooru

// Gelbooru notes (translations) over the artwork: a faint box per note, placed in the image box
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

            // Two-tone outline (dark outside, white inside) so the box reads on bright and dark
            // artwork alike.
            Rectangle {
                anchors.fill: parent
                radius: 4
                color: "transparent"
                border.width: 1
                border.color: box.active ? "#b3000000" : "#80000000"
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                radius: 3
                color: box.active ? "#2effffff" : "#14ffffff"
                border.width: box.active ? 2 : 1
                border.color: box.active ? "#ffffffff" : "#d9ffffff"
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

    Rectangle {
        id: bubble
        readonly property var note: root.activeIndex >= 0 && root.activeIndex < root.notes.length
            ? root.notes[root.activeIndex] : null
        readonly property var place: note
            ? ViewerLogic.noteBubble(root.boxOf(note), width, height, root.width, root.height)
            : ({ x: 0, y: 0 })
        visible: note !== null
        x: place.x
        y: place.y
        width: label.width + 20
        height: label.height + 14
        radius: 10
        color: Theme.viewerGlass
        border.width: 1
        border.color: Theme.glassBorder

        Text {
            id: label
            x: 10
            y: 7
            width: Math.min(implicitWidth, 320)
            text: bubble.note ? ViewerLogic.noteText(bubble.note.body) : ""
            textFormat: Text.StyledText
            wrapMode: Text.Wrap
            color: "white"
            font.pixelSize: Theme.fontSize + 1
            lineHeight: 1.15
        }
    }
}
