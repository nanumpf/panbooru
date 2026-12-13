import QtQuick
import QtQuick.Effects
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
    /// What the bubble keeps clear of: the viewer controls on screen ([{x, y, width, height}] in
    /// this item's coordinates, [] while they are hidden) and the open details panel on the right.
    property var avoid: []
    property real rightInset: 0
    /// The artwork under this layer (same coordinates), blurred behind the bubble. Null: no blur.
    property Item backdrop: null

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

    /// Index of the note box at `point` (this item's coordinates), or -1. Where boxes overlap the
    /// smallest wins, as it is drawn on top.
    function indexAt(point) {
        let best = -1;
        let bestArea = Infinity;
        for (let i = 0; i < notes.length; ++i) {
            const b = boxOf(notes[i]);
            const area = notes[i].width * notes[i].height;
            if (point.x >= b.x && point.x <= b.x + b.width && point.y >= b.y && point.y <= b.y + b.height
                    && area < bestArea) {
                best = i;
                bestArea = area;
            }
        }
        return best;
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
            // Smaller boxes stack on top, so a note inside a bigger one stays reachable.
            z: -modelData.width * modelData.height
            x: rect.x
            y: rect.y
            width: rect.width
            height: rect.height
            visible: width > 0 && height > 0

            // Two-tone outline (dark outside, light inside) so the box reads on bright and dark
            // artwork alike; the hovered box's inner line takes the accent, tying it to its bubble.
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
                color: box.active ? "#1fbcc9e4" : "#12ffffff"
                border.width: box.active ? 2 : 1
                border.color: box.active ? Theme.accent : "#d9ffffff"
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

    // The note's text: a dark see-through card beside its box. It shows and changes
    // at once (no animation).
    Rectangle {
        id: bubble
        readonly property var note: root.activeIndex >= 0 && root.activeIndex < root.notes.length
            ? root.notes[root.activeIndex] : null
        readonly property alias label: label
        readonly property var place: note
            ? ViewerLogic.noteBubble(root.boxOf(note), width, height, root.width, root.height,
                                     root.avoid, root.rightInset)
            : ({ x: 0, y: 0 })
        visible: note !== null
        readonly property alias frost: frost
        readonly property alias tint: tint

        x: place.x
        y: place.y
        width: label.width + 24
        height: label.height + 18
        radius: 10
        color: "transparent"

        // Frosted glass: the art right behind the bubble, captured with a margin (so the blur has
        // something to spread at the edges), blurred and cut to the bubble's rounded shape.
        readonly property real frostPad: 24
        ShaderEffectSource {
            id: frostSource
            visible: false
            sourceItem: root.backdrop
            live: true
            hideSource: false
            sourceRect: Qt.rect(bubble.x - bubble.frostPad, bubble.y - bubble.frostPad,
                                bubble.width + 2 * bubble.frostPad, bubble.height + 2 * bubble.frostPad)
            width: sourceRect.width
            height: sourceRect.height
        }
        Item {
            id: frostMask
            visible: false
            layer.enabled: true
            width: frostSource.width
            height: frostSource.height
            Rectangle {
                x: bubble.frostPad
                y: bubble.frostPad
                width: bubble.width
                height: bubble.height
                radius: bubble.radius
            }
        }
        MultiEffect {
            id: frost
            visible: root.backdrop !== null && bubble.visible
            x: -bubble.frostPad
            y: -bubble.frostPad
            width: frostSource.width
            height: frostSource.height
            source: frostSource
            autoPaddingEnabled: false
            blurEnabled: true
            blur: 1.0
            blurMax: 32
            maskEnabled: true
            maskSource: frostMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }
        // The tint over it: dark enough that the text keeps at least 7:1 contrast even over a
        // white page (blur cannot help there: white stays white).
        Rectangle {
            id: tint
            anchors.fill: parent
            radius: bubble.radius
            color: "#d10b0d11"
            border.width: 1
            border.color: "#26ffffff"
        }

        Text {
            id: label
            x: 12
            y: 9
            width: Math.min(implicitWidth, 300)
            text: bubble.note ? ViewerLogic.noteText(bubble.note.body) : ""
            textFormat: Text.StyledText
            wrapMode: Text.Wrap
            color: Theme.text
            font.family: Theme.fontFamily
            font.pixelSize: 14
            lineHeight: 1.3
        }
    }
}
