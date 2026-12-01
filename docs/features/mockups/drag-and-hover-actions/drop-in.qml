import QtQuick
import Panbooru
import "../kit"

// A Gelbooru post link dragged in from a browser. The content area shows one quiet drop zone;
// the sidebar keeps working as a drop target for posts (not for links).
AppFrame {
    id: frame
    sidebar.views: [
        { label: "kantoku", icon: "artist", color: Theme.red, active: true },
        { label: "hatsune_miku", icon: "character", color: Theme.green },
        { label: "scenery sky", icon: "search" }
    ]
    ExploreView {
        id: ex
        search.query: "kantoku"; tileSeed: 5
        Rectangle { anchors.fill: parent; color: "#e60c0d10" }
        Canvas {
            id: zone
            anchors.fill: parent; anchors.margins: 18
            onPaint: {
                const c = getContext("2d");
                c.reset();
                c.strokeStyle = "#8fb5e5"; c.globalAlpha = 0.7;
                c.lineWidth = 1.5; c.setLineDash([6, 5]);
                const r = 18, w = width - 1, h = height - 1;
                c.beginPath();
                c.moveTo(r + 0.5, 0.5); c.arcTo(w, 0.5, w, h, r); c.arcTo(w, h, 0.5, h, r);
                c.arcTo(0.5, h, 0.5, 0.5, r); c.arcTo(0.5, 0.5, w, 0.5, r); c.stroke();
            }
        }
        Column {
            anchors.centerIn: parent
            spacing: 10
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 52; height: 52; radius: 16
                color: Qt.alpha(Theme.blue, 0.14)
                Icon { anchors.centerIn: parent; name: "external"; size: 24; color: Theme.blue }
            }
            Text { anchors.horizontalCenter: parent.horizontalCenter
                   text: "Open post 9876543"; color: Theme.text
                   font.pixelSize: 17; font.weight: Font.Medium; font.family: Theme.fontFamily }
            Text { anchors.horizontalCenter: parent.horizontalCenter
                   text: "In a new view below kantoku"; color: Theme.textMuted
                   font.pixelSize: 13; font.family: Theme.fontFamily }
        }
        // The browser's own drag image of the link, under the cursor.
        Rectangle {
            x: ex.width / 2 + 60; y: ex.height / 2 + 70
            width: link.implicitWidth + 20; height: 28; radius: 6
            color: "#e6f2f2f4"
            Text { id: link; anchors.centerIn: parent; text: "gelbooru.com/index.php?page=post&s=view&id=9876543"
                   color: "#1a1b1e"; font.pixelSize: 12; font.family: Theme.fontFamily }
        }
        Item { x: ex.width / 2 + 52; y: ex.height / 2 + 60; width: 18; height: 26; Cursor {} }
    }
}
