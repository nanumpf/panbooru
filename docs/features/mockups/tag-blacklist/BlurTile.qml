import QtQuick
import QtQuick.Effects
import Panbooru
import "../kit"

// A blacklisted post in blur mode: the art heavily blurred and dimmed inside the squircle, with a
// small glass eye in the middle. `peek` shows the hover state (label "Blacklisted · click to show").
Item {
    id: root
    property real hue: 0.6
    property int seed: 1
    property real light: 0.45
    property bool peek: false
    property real radius: Theme.squircleRadius
    SquircleMask {
        anchors.fill: parent
        radius: root.radius
        Item {
            anchors.fill: parent
            Art { id: art; anchors.fill: parent; hue: root.hue; seed: root.seed; light: root.light; visible: false }
            MultiEffect {
                source: art; anchors.fill: parent
                blurEnabled: true; blur: 1.0; blurMax: 64; autoPaddingEnabled: false
                saturation: -0.3
            }
            Rectangle { anchors.fill: parent; color: "#66101318" }
        }
    }
    Rectangle {
        anchors.centerIn: parent
        height: 30; radius: 15
        width: root.peek ? peekRow.implicitWidth + 24 : 30
        color: "#b3101318"; border.width: 1; border.color: "#1affffff"
        Row {
            id: peekRow
            anchors.centerIn: parent
            spacing: 6
            Icon { name: "eye"; size: 15; color: Theme.text; anchors.verticalCenter: parent.verticalCenter }
            Text { visible: root.peek; text: "Show"; color: Theme.text; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter }
        }
    }
}
