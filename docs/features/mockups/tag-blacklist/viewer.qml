import QtQuick
import QtQuick.Effects
import Panbooru
import "../kit"

// Viewer on a blacklisted post (blur mode, or opened from a revealed search): the image and the
// image-derived backdrop are blurred; one glass card in the middle names the matching rule and
// offers "Show". Tags stay readable in the panel so the owner can see why.
ViewerFrame {
    id: frame
    hue: 0.02; seed: 61; aspect: 0.74
    panelWidth: 0
    Tok { id: k }
    // Blur the stage image in place: hide the frame's sharp image, draw a blurred copy.
    Component.onCompleted: frame.image.opacity = 0
    Item {
        id: blurred
        readonly property real fitH: Math.min(frame.height - 60, (frame.width - 160) / frame.aspect)
        width: fitH * frame.aspect; height: fitH
        anchors.centerIn: parent
        clip: true
        Art { id: art; anchors.fill: parent; hue: frame.hue; seed: frame.seed; light: 0.5; visible: false }
        MultiEffect {
            anchors.fill: parent; source: art
            blurEnabled: true; blur: 1.0; blurMax: 64; autoPaddingEnabled: false
            saturation: -0.3; brightness: -0.12
        }
    }
    Rectangle {
        anchors.centerIn: parent
        width: 300; height: col.implicitHeight + 40
        radius: 16; color: "#b3101318"; border.width: 1; border.color: "#1affffff"
        Column {
            id: col
            anchors.centerIn: parent
            width: parent.width - 48
            spacing: 8
            Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "eye"; size: 22; color: Theme.text }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: "Blacklisted"; color: Theme.text; font.pixelSize: 15; font.weight: Font.Medium }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: k.g("blood") + " " + k.neg(k.g("comic")); textFormat: Text.StyledText; font.pixelSize: 13 }
            Item { width: 1; height: 6 }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8
                PbButton { text: "Show" }
                PbButton { text: "Next"; variant: "quiet" }
            }
        }
    }
}
