import QtQuick
import Panbooru
import "../kit"
import "matches.js" as M

// The same matches as rows: narrower, but the pictures are small.
Page {
    id: page
    Rectangle { parent: page; z: 10; anchors.fill: parent; color: Theme.scrim }
    LookupWindow {
        parent: page; z: 11
        anchors.centerIn: parent
        bodyHeight: 266; seedWidth: 200
        footer: "61 SauceNAO searches left today"
        Column {
            width: parent.width
            spacing: 2
            Text { text: "Possible matches"; color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily; bottomPadding: 6 }
            Repeater {
                model: M.list
                Rectangle {
                    required property var modelData
                    required property int index
                    width: parent.width; height: 58; radius: 12
                    color: index === 0 ? Theme.popupHover : "transparent"
                    Tile { x: 6; y: 5; width: 38; height: 48; radius: 9; hue: modelData.hue; seed: modelData.seed; light: modelData.light }
                    Text { x: 58; anchors.verticalCenter: parent.verticalCenter; text: modelData.p + "%"; color: Theme.text; font.pixelSize: 15; font.family: Theme.fontFamily }
                    Text { x: 116; anchors.verticalCenter: parent.verticalCenter; text: modelData.s; color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                }
            }
        }
    }
}
