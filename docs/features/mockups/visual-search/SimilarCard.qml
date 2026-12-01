import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"

// "Similar" card of the viewer's right panel (between Details and Tags): six nearest library
// images as small squircles, "All N" opens the Similar view. `state`: "ready" | "loading" |
// "indexing" | "off" | "none" | "remote".
ViewerGlass {
    id: root
    property string state: "ready"
    property var tiles: []          // [{hue, seed, light}]
    property int total: 48
    property string title: qsTr("Similar")
    property string note: ""
    property int highlight: -1
    radius: 14
    implicitHeight: col.implicitHeight + 32

    ColumnLayout {
        id: col
        x: 16; y: 15
        width: parent.width - 32
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text {
                text: root.title
                color: "#c6cdd8"
                font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily
            }
            Item { Layout.fillWidth: true }
            Text {
                visible: root.state === "ready" || root.state === "remote"
                text: qsTr("All %1").arg(root.total)
                color: "#abbfdc"
                font.pixelSize: 12; font.family: Theme.fontFamily
            }
            Icon {
                visible: root.state === "ready" || root.state === "remote"
                name: "right"; size: 12; color: "#abbfdc"
            }
        }
        Grid {
            id: grid
            visible: root.state === "ready" || root.state === "remote"
            columns: 3
            spacing: 4
            readonly property real cell: (col.width - 8) / 3
            Repeater {
                model: root.tiles
                Item {
                    required property var modelData
                    required property int index
                    width: grid.cell; height: grid.cell
                    Tile {
                        anchors.fill: parent
                        radius: 12
                        hue: modelData.hue; seed: modelData.seed
                        light: modelData.light !== undefined ? modelData.light : 0.45
                        favorite: !!modelData.favorite
                    }
                    Rectangle {
                        visible: index === root.highlight
                        anchors.fill: parent; anchors.margins: -3
                        radius: 15; color: "transparent"
                        border.width: 2; border.color: Theme.focus
                    }
                }
            }
        }
        // Loading: skeleton squircles plus a spinner.
        Grid {
            visible: root.state === "loading"
            columns: 3; spacing: 4
            readonly property real cell: (col.width - 8) / 3
            Repeater {
                model: 6
                Rectangle { width: parent.cell; height: parent.cell; radius: 12; color: "#12ffffff" }
            }
        }
        Text {
            visible: root.note !== ""
            Layout.fillWidth: true
            text: root.note
            color: "#87909d"
            font.pixelSize: 11; font.family: Theme.fontFamily
            wrapMode: Text.Wrap
            lineHeight: 1.2
        }
    }
}
