import QtQuick
import Panbooru
import "../kit"

// Close-up of an album gallery: no permanent badge. Hovering a post that is deleted on Gelbooru
// shows one quiet glass chip at the tile's bottom-left (where the video badge would sit).
Rectangle {
    width: 1100; height: 560
    color: Theme.background
    MockGallery {
        id: gal
        x: 14; y: 14
        width: parent.width - 28
        tiles: {
            const t = sample(14, 9);
            t[5].hovered = true;
            return t;
        }
    }
    // The hovered tile: second row, found from the gallery's layout.
    Item {
        id: probe
        readonly property var rows: gal.rows
        readonly property real tileX: {
            const r = rows[1]; let x = 0;
            for (let i = 0; i < r.items.length; ++i) { if (r.items[i] === 5) return x; x += gal.tiles[r.items[i]].a * r.h + gal.gap; }
            return 0;
        }
        readonly property real tileW: gal.tiles[5].a * rows[1].h
        x: gal.x + tileX
        y: gal.y + rows[0].h + gal.gap
        width: tileW; height: rows[1].h
        Rectangle {
            anchors.fill: parent; radius: 18; color: "#14ffffff"
        }
        Rectangle {
            anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 9
            width: chipRow.implicitWidth + 16; height: 22; radius: 7
            color: "#b3101318"; border.width: 1; border.color: "#1affffff"
            Row {
                id: chipRow
                anchors.centerIn: parent
                spacing: 5
                Icon { name: "alert"; size: 11; color: Theme.red; anchors.verticalCenter: parent.verticalCenter }
                Text { text: "Deleted on Gelbooru"; color: Theme.text; font.pixelSize: 11; font.family: Theme.fontFamily }
            }
        }
    }
}
