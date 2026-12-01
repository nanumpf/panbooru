import QtQuick
import QtQuick.Layouts
import Panbooru

// viewer/TagPanel.qml with machine tags: faint category color, confidence instead of the post
// count, accept/remove on hover, and Keep all / Clear for the whole set.
ViewerGlass {
    id: root
    property var groups: []
    property int hoverIndex: -1      // global row index drawn hovered
    property bool machine: true
    radius: 14
    implicitHeight: col.implicitHeight + 36
    readonly property var colors: ({
        artist: Theme.red, character: Theme.green, copyright: Theme.pink,
        metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99"
    })
    Column {
        id: col
        x: 18; y: 16
        width: parent.width - 36
        spacing: 12
        RowLayout {
            visible: root.machine
            width: parent.width
            spacing: 4
            Text { Layout.fillWidth: true; text: "Suggested tags"; color: "#c6cdd8"; font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
            TaskButton { text: "Keep all" }
            TaskButton { text: "Clear"; quiet: true }
        }
        Repeater {
            model: root.groups
            delegate: Column {
                id: group
                required property var modelData
                width: col.width
                spacing: 5
                Text { text: group.modelData.label; color: "#c6cdd8"; font.pixelSize: 11; font.weight: Font.DemiBold; font.family: Theme.fontFamily }
                Repeater {
                    model: group.modelData.tags
                    delegate: Item {
                        id: row
                        required property var modelData
                        readonly property bool hot: modelData.hover === true
                        width: group.width
                        height: label.implicitHeight + 4
                        Rectangle { visible: row.hot; x: -6; y: -2; width: parent.width + 12; height: parent.height + 4; radius: 6; color: "#12ffffff" }
                        Text {
                            id: label
                            y: 2
                            width: parent.width - 64
                            text: row.modelData.display
                            wrapMode: Text.Wrap
                            color: root.colors[group.modelData.category] || Theme.blue
                            opacity: row.modelData.machine ? 0.58 : 1
                            font.pixelSize: 12; font.family: Theme.fontFamily
                            font.underline: row.hot
                        }
                        Text {
                            visible: !row.hot
                            anchors.right: parent.right
                            y: 4
                            text: row.modelData.machine ? Math.round(row.modelData.conf * 100) + "%" : row.modelData.count
                            color: "#6e7887"
                            opacity: row.modelData.machine ? 0.85 : 1
                            font.pixelSize: 10; font.family: Theme.fontFamily; font.features: { "tnum": 1 }
                        }
                        Row {
                            visible: row.hot
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2
                            Rectangle { width: 20; height: 20; radius: 5; color: "#1affffff"
                                Icon { anchors.centerIn: parent; name: "check"; size: 13; color: Theme.green } }
                            Rectangle { width: 20; height: 20; radius: 5; color: "transparent"
                                Icon { anchors.centerIn: parent; name: "x"; size: 13; color: Theme.textMuted } }
                        }
                    }
                }
            }
        }
    }
}
