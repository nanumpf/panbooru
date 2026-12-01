import QtQuick
import QtQuick.Layouts
import Panbooru
import "../kit"
import "tiles.js" as T

// Find by image: an image file dragged from Finder over the window. The whole content area
// becomes one drop target; dropping opens a Similar view seeded by the file.
AppFrame {
    id: app
    sidebar.page: "favorites"
    sidebar.views: [ { label: "kantoku", icon: "artist", color: Theme.red }, { label: "scenery sky", icon: "search" } ]
    LibraryPage {
        id: page
        title: qsTr("Favorites")
        tiles: T.near(30, 0.3, 0.5, 0.45, 51, 0)
        Rectangle { anchors.fill: parent; color: "#cc0c0d10" }
        Rectangle {
            anchors.fill: parent; anchors.margins: 16
            radius: 22; color: "transparent"
            Canvas {
                anchors.fill: parent
                onPaint: {
                    const c = getContext("2d"); c.reset();
                    c.strokeStyle = "#90a9c5"; c.lineWidth = 1.5; c.setLineDash([6, 5]);
                    const r = 22, w = width - 2, h = height - 2;
                    c.beginPath(); c.roundedRect(1, 1, w, h, r, r); c.stroke();
                }
            }
            ColumnLayout {
                anchors.centerIn: parent
                spacing: 10
                Icon { Layout.alignment: Qt.AlignHCenter; name: "image"; size: 32; color: Theme.blue }
                Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("Drop to find similar images"); color: Theme.text
                       font.pixelSize: 20; font.weight: Font.Medium; font.family: Theme.fontFamily }
                Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("Searches your whole library. The file is not added.")
                       color: Theme.textMuted; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
            }
        }
        // The dragged file under the cursor.
        Tile { x: 690; y: 560; width: 96; height: 120; radius: 12; hue: 0.62; seed: 77; light: 0.4; rotation: -4; opacity: 0.92 }
    }
}
