import QtQuick
import Panbooru
import "../kit"

// An image file dragged over the page area.
Page {
    Rectangle { anchors.fill: parent; color: "#cc0c0d10" }
    Canvas {
        anchors.fill: parent; anchors.margins: 16
        onPaint: {
            const c = getContext("2d"); c.reset();
            c.strokeStyle = "#8fb5e5"; c.lineWidth = 1.5; c.setLineDash([6, 5]);
            c.beginPath(); c.roundedRect(1, 1, width - 2, height - 2, 22, 22); c.stroke();
        }
    }
    Column {
        anchors.centerIn: parent
        spacing: 12
        Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "search"; size: 30; color: Theme.blue }
        Text { anchors.horizontalCenter: parent.horizontalCenter; text: "Find on Gelbooru"; color: Theme.text; font.pixelSize: 20; font.weight: Font.Medium; font.family: Theme.fontFamily }
    }
    Tile { x: 700; y: 520; width: 96; height: 128; radius: 12; hue: 0.62; seed: 77; light: 0.42; opacity: 0.92 }
}
