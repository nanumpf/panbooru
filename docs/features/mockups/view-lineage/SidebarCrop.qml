import QtQuick
import QtQuick.Layouts
import Panbooru

// Top of the real sidebar (brand, workspace chip, New search) and an exploration view list
// built from LineageRow. `rows`: [{label, icon, tint, depth, active, hovered, lines, elbow,
// last, stem, pass, trailing, chevron, family, lineColor}]. Children are overlays.
Item {
    id: root
    property var rows: []
    property color lineColor: "#4a5160"
    property real indent: 16
    property bool fadeBottom: true
    default property alias overlays: top.data
    readonly property real listY: 48 + 40 + 16
    width: Theme.sidebarWidth
    height: 560
    clip: true

    Rectangle {
        anchors.fill: parent
        color: "#101115"
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#22242b" }
    }

    Item {
        x: 10; width: parent.width - 21; height: 48
        Row {
            anchors.left: parent.left; anchors.leftMargin: 9; anchors.verticalCenter: parent.verticalCenter
            spacing: 12
            Rectangle { width: 24; height: 24; radius: 7; color: "transparent"; border.width: 1; border.color: "#575c69" }
            Text { text: "Panbooru"; color: Theme.text; font.pixelSize: 17; font.weight: Font.DemiBold; font.letterSpacing: -0.5 }
        }
        Rectangle {
            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
            width: chip.implicitWidth; height: 28; radius: 8; color: "#1b1d24"
            Row { id: chip; anchors.verticalCenter: parent.verticalCenter; leftPadding: 9; rightPadding: 7; spacing: 6
                Text { text: "Main"; color: Theme.textMuted; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
                Icon { name: "log-out"; size: 14; color: Theme.textMuted; anchors.verticalCenter: parent.verticalCenter } }
        }
    }
    Rectangle {
        x: 10; y: 48; width: parent.width - 21; height: 40
        radius: 9; color: "#1b1d24"
        Row { anchors.left: parent.left; anchors.leftMargin: 12; anchors.verticalCenter: parent.verticalCenter; spacing: 10
            Icon { name: "plus"; size: 18; color: "#a5a9b4" }
            Text { text: "New search"; color: "#a5a9b4"; font.pixelSize: Theme.fontSize; anchors.verticalCenter: parent.verticalCenter } }
    }
    Column {
        id: list
        x: 10; y: root.listY
        width: parent.width - 25
        spacing: 2
        Repeater {
            model: root.rows
            LineageRow {
                required property var modelData
                width: list.width
                indent: root.indent
                label: modelData.label
                icon: modelData.icon || "search"
                tint: modelData.tint !== undefined ? modelData.tint : Theme.blue
                depth: modelData.depth || 0
                active: !!modelData.active
                hovered: !!modelData.hovered
                lines: !!modelData.lines
                elbow: modelData.elbow !== undefined ? modelData.elbow : (modelData.depth || 0) > 0
                last: !!modelData.last
                stem: !!modelData.stem
                pass: modelData.pass || []
                half: modelData.half || []
                trailing: modelData.trailing || ""
                chevron: modelData.chevron || ""
                family: !!modelData.family
                lineColor: modelData.lineColor !== undefined ? modelData.lineColor : root.lineColor
            }
        }
    }
    Rectangle {
        visible: root.fadeBottom
        anchors.bottom: parent.bottom; width: parent.width - 1; height: 40
        gradient: Gradient {
            GradientStop { position: 0; color: "#00101115" }
            GradientStop { position: 1; color: "#101115" }
        }
    }
    Item { id: top; anchors.fill: parent }
}
