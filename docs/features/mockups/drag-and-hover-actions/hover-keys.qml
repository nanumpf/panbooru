import QtQuick
import Panbooru
import "../kit"

// Keys act on the hovered tile. Three moments right after a key press.
Rectangle {
    id: page
    width: 1440; height: 480
    color: Theme.background

    component Panel: Column {
        id: p
        property string keys
        property string head
        property string body
        default property alias tile: holder.data
        spacing: 14
        width: 380
        Item { id: holder; width: 380; height: 300 }
        Row {
            spacing: 10
            KeyCaps { shortcut: p.keys; anchors.verticalCenter: parent.verticalCenter }
            Text { text: p.head; color: Theme.text; font.pixelSize: 14; font.weight: Font.DemiBold
                   font.family: Theme.fontFamily; anchors.verticalCenter: parent.verticalCenter }
        }
        Text { text: p.body; width: 380; wrapMode: Text.Wrap; color: Theme.textMuted
               font.pixelSize: 12; font.family: Theme.fontFamily; lineHeight: 1.15 }
    }

    Row {
        x: 70; y: 50
        spacing: 85

        Panel {
            keys: "W"; head: "Favorite the hovered post"
            body: "The heart fills with one short pulse and the red outline appears. No toast: the change is where the eyes already are."
            Tile { anchors.fill: parent; hue: 0.95; seed: 31; light: 0.5; favorite: true
                TileAct { favorite: true; pulse: true }
                Cursor { x: 170; y: 150 }
            }
        }
        Panel {
            keys: "S"; head: "Quick add with a target album"
            body: "The album button turns green and a small pill names the album for a second. Without a target, S opens the picker on the tile instead."
            Tile { anchors.fill: parent; hue: 0.55; seed: 44; light: 0.45
                TileAct { inTarget: true }
                Chip { text: "Wallpapers" }
                Cursor { x: 150; y: 120 }
            }
        }
        Panel {
            keys: "W"; head: "Hovering a selected tile"
            body: "Like dragging, a key on a selected tile acts on the whole selection. The pill gives the count, since most of the change is off this tile."
            Tile { anchors.fill: parent; hue: 0.12; seed: 52; light: 0.5; favorite: true
                SelectMark {}
                TileAct { favorite: true }
                Chip { text: "3 favorited"; icon: "heart-fill"; tint: Theme.red }
                Cursor { x: 200; y: 140 }
            }
        }
    }
}
