import QtQuick
import Panbooru
import "../kit"

// Viewer with the related strip: the post is the second child of a parent with four children.
ViewerFrame {
    hue: 0.58; seed: 23; aspect: 0.7
    // The strip floats over the image; it never resizes it (the family arrives after the image).

    RelatedStrip {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 20
        countText: qsTr("3 of 5")
        items: [
            { a: 0.7, hue: 0.58, seed: 21, parent: true },
            { a: 0.7, hue: 0.60, seed: 22 },
            { a: 0.7, hue: 0.58, seed: 23, current: true },
            { a: 0.7, hue: 0.56, seed: 24 },
            { a: 1.3, hue: 0.62, seed: 25 }
        ]
    }
}
