import QtQuick
import QtQuick.Shapes
import Panbooru

// The reviewed boundary inside one gallery row (drawn by Gallery's row delegate). Everything
// before it in reading order has been reviewed: the line runs through the gap under the row up
// to the frontier tile, up through the gap after it, and along the gap above the rest of the
// row. When the frontier is the last tile of its row it is a single line under the row.
//
// Coordinates are the row delegate's: tiles sit at x = sidePadding + tile.x, y = 0.
Item {
    id: root

    property var tiles: []
    property int frontierIndex: -1
    property int lastIndex: -1
    property real sidePadding: 0
    property real rowWidth: 0
    property real rowHeight: 0
    property real gap: 4
    property string text: ""

    readonly property color lineColor: "#e2b84a"

    readonly property var frontierTile: {
        for (const t of tiles || [])
            if (t.index === frontierIndex)
                return t;
        return null;
    }
    readonly property var endTile: tiles && tiles.length ? tiles[tiles.length - 1] : null
    readonly property bool atRowEnd: frontierIndex === lastIndex
    readonly property real lineStart: sidePadding
    readonly property real lineEnd: endTile ? sidePadding + endTile.x + endTile.width : rowWidth - sidePadding
    readonly property real bottomY: rowHeight + gap / 2
    readonly property real topY: -gap / 2
    readonly property real stepX: frontierTile ? sidePadding + frontierTile.x + frontierTile.width + gap / 2
                                               : lineEnd

    width: rowWidth
    height: rowHeight

    Repeater {
        // Dark halo under the gold line so it reads on any thumbnail.
        model: [{ color: Qt.rgba(0, 0, 0, 0.55), width: 4 }, { color: root.lineColor, width: 2 }]
        delegate: Shape {
            required property var modelData
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: modelData.color
                strokeWidth: modelData.width
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin
                startX: root.lineStart; startY: root.bottomY
                PathLine { x: root.atRowEnd ? root.lineEnd : root.stepX; y: root.bottomY }
                PathLine { x: root.atRowEnd ? root.lineEnd : root.stepX; y: root.atRowEnd ? root.bottomY : root.topY }
                PathLine { x: root.lineEnd; y: root.atRowEnd ? root.bottomY : root.topY }
            }
        }
    }

    Rectangle {
        visible: root.text !== ""
        readonly property real wanted: (root.atRowEnd ? root.lineEnd : root.stepX) - width - 10
        x: Math.max(root.lineStart + 8, wanted)
        y: root.bottomY - height / 2
        height: 22
        radius: 11
        width: label.implicitWidth + 18
        color: "#e612151b"
        border.width: 1
        border.color: root.lineColor
        Row {
            id: label
            anchors.centerIn: parent
            spacing: 5
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: "check"
                size: 11
                color: root.lineColor
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root.text
                color: root.lineColor
                font.pixelSize: 11
                font.weight: Font.DemiBold
                font.family: Theme.fontFamily
            }
        }
    }
}
