import QtQuick
import Panbooru

// Compact fan cover (Album-Fan spec): primary image upright in front, up to three supporting
// images behind it at small, evenly stepped rotations. `hovered` (or keyboard focus) gently
// explodes the stack. Only available distinct images are drawn; no image at all shows the
// placeholder icon.
//
//   AlbumFan { slots: CollectionData.fanSlots(album.cover); hovered: card.hovered }
Item {
    id: root

    // Four entries, each `{itemId, src, available, blacklisted}` or null. Blacklisted faces are
    // drawn blurred (CollectionData.faceBlurred).
    property var slots: [null, null, null, null]
    property bool hovered: false
    property string placeholderIcon: "book-image"
    property int sheetWidth: 145
    property int sheetHeight: 165
    property bool reduceMotion: false

    readonly property var supports: [slots[1], slots[2], slots[3]].filter(s => s)
    readonly property bool isEmpty: !slots[0] && supports.length === 0

    implicitWidth: sheetWidth + 8
    implicitHeight: sheetHeight + 15

    // Supporting layers, farthest first so the nearest ends up over it.
    Repeater {
        model: root.supports.length
        delegate: Item {
            id: layer
            required property int index
            // index 0 is drawn first (farthest back). layerNo 1 is the closest to the primary.
            readonly property int layerNo: root.supports.length - index
            readonly property var face: root.supports[root.supports.length - 1 - index]
            readonly property real step: root.hovered ? 3 : 2
            width: root.sheetWidth
            height: root.sheetHeight
            x: 3
            y: root.height - height - (root.hovered ? [0, 5, 10, 14][layerNo] : [0, 3, 5, 7][layerNo])
            z: index
            transformOrigin: Item.Bottom
            rotation: layerNo * step
            Behavior on rotation { enabled: !root.reduceMotion; NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
            Behavior on y { enabled: !root.reduceMotion; NumberAnimation { duration: 250; easing.type: Easing.OutCubic } }
            Sheet { anchors.fill: parent; face: layer.face }
        }
    }

    Sheet {
        visible: !root.isEmpty
        x: 3
        y: root.height - height
        width: root.sheetWidth
        height: root.sheetHeight
        z: 10
        face: root.slots[0] || null
    }

    Rectangle {
        visible: root.isEmpty
        x: 3
        y: root.height - height
        width: root.sheetWidth
        height: root.sheetHeight
        radius: 14
        color: "#191e27"
        Icon {
            anchors.centerIn: parent
            name: root.placeholderIcon
            size: 38
            color: "#535e73"
        }
    }

    component Sheet: Item {
        id: sheet
        property var face: null
        readonly property string url: CollectionData.faceSource(face)
        readonly property bool blurred: CollectionData.faceBlurred(face) && url !== ""
        SquircleImage {
            visible: !sheet.blurred
            anchors.fill: parent
            radius: 14
            placeholderColor: "#191e27"
            source: sheet.url
            sourceSize: Qt.size(Math.ceil(width * 2), Math.ceil(height * 2))
        }
        Loader {
            anchors.fill: parent
            active: sheet.blurred
            sourceComponent: BlurredCover { radius: 14; source: sheet.url }
        }
        Icon {
            visible: sheet.url === ""
            anchors.centerIn: parent
            name: "image"
            size: 22
            color: "#535e73"
        }
    }
}
