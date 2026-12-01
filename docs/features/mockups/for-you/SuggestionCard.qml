import QtQuick
import Panbooru
import "../kit"

// One "For you" suggestion: three preview thumbnails (new posts from the search it opens),
// the query in tag colors, and one reason line. States: normal, hovered (actions on glass),
// loading (empty tiles), dismissed (inline undo).
Item {
    id: root
    property string title: ""          // StyledText, tag-colored
    property string reason: ""
    property real hue: 0.6
    property int seed: 1
    property bool hovered: false
    property bool loading: false
    property bool dismissed: false
    property string dismissedText: ""
    property bool offline: false       // previews from the owner's own saved posts
    readonly property real thumbH: 108
    width: 268
    height: 164

    Rectangle {
        visible: root.hovered && !root.dismissed
        x: -8; y: -8; width: parent.width + 16; height: parent.height + 12
        radius: 15
        color: "#141820"
        border.width: 1
        border.color: "#232934"
    }

    Row {
        id: strip
        visible: !root.dismissed
        width: parent.width
        height: root.thumbH
        spacing: 4
        Repeater {
            model: 3
            Item {
                required property int index
                width: (strip.width - 8) / 3
                height: strip.height
                Tile {
                    visible: !root.loading
                    anchors.fill: parent
                    radius: 15
                    hue: (root.hue + index * 0.045) % 1
                    seed: root.seed * 7 + index * 3
                    light: 0.38 + (index % 2) * 0.08
                    favorite: root.offline
                }
                SquircleMask {
                    visible: root.loading
                    anchors.fill: parent
                    radius: 15
                    Rectangle { anchors.fill: parent; color: Theme.tileBg }
                }
            }
        }
    }

    // Hover actions, glass over the strip's top-right corner.
    Rectangle {
        visible: root.hovered && !root.dismissed
        anchors.right: strip.right; anchors.top: strip.top; anchors.margins: 7
        width: actions.implicitWidth + 6; height: 32
        radius: 10
        color: Theme.viewerGlass
        border.width: 1; border.color: Theme.glassBorder
        Row {
            id: actions
            anchors.centerIn: parent
            spacing: 0
            Repeater {
                model: [ "plus", "saved", "x" ]
                Item {
                    required property string modelData
                    required property int index
                    width: 28; height: 28
                    Rectangle { anchors.fill: parent; radius: 7; color: "transparent" }
                    Icon { anchors.centerIn: parent; name: modelData; size: 15; color: Theme.text }
                }
            }
        }
    }

    Text {
        id: titleText
        visible: !root.dismissed
        y: root.thumbH + 11
        width: parent.width
        text: root.title
        textFormat: Text.StyledText
        color: Theme.text
        font.pixelSize: 14; font.weight: Font.Medium; font.family: Theme.fontFamily
        elide: Text.ElideRight
    }
    Text {
        visible: !root.dismissed
        anchors.top: titleText.bottom; anchors.topMargin: 3
        width: parent.width
        text: root.reason
        color: Theme.textMuted
        font.pixelSize: 12; font.family: Theme.fontFamily
        elide: Text.ElideRight
    }

    // Dismissed: the slot keeps its size for a few seconds with an undo.
    Rectangle {
        visible: root.dismissed
        width: parent.width; height: root.thumbH
        radius: 15
        color: "transparent"
        border.width: 1; border.color: "#262c37"
        Column {
            anchors.centerIn: parent
            spacing: 6
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: root.dismissedText
                color: Theme.textMuted
                font.pixelSize: 12; font.family: Theme.fontFamily
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "Undo"
                color: Theme.blue
                font.pixelSize: 12; font.weight: Font.Medium; font.family: Theme.fontFamily
            }
        }
    }
}
