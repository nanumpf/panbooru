import QtQuick
import Panbooru
import "../kit"
import "matches.js" as M

// Several possible matches, as pictures beside yours. A click opens the post.
Page {
    id: page
    Rectangle { parent: page; z: 10; anchors.fill: parent; color: Theme.scrim }
    LookupWindow {
        parent: page; z: 11
        anchors.centerIn: parent
        width: 800; bodyHeight: 224; seedWidth: 168
        footer: "61 SauceNAO searches left today"
        Column {
            spacing: 12
            Text { text: "Possible matches"; color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            Row {
                spacing: 10
                Repeater {
                    model: M.list
                    Column {
                        required property var modelData
                        required property int index
                        spacing: 7
                        Tile { width: 127; height: 152; hue: modelData.hue; seed: modelData.seed; light: modelData.light
                               Rectangle { visible: index === 0; anchors.fill: parent; anchors.margins: -3; radius: 20; color: "transparent"; border.width: 2; border.color: Theme.focus } }
                        Text { text: modelData.p + "%"; color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                        Text { text: modelData.s; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                    }
                }
            }
        }
    }
}
