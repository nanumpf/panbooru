import QtQuick
import Panbooru
import "../kit"

// Slideshow running in the viewer, pointer just moved: the usual chrome plus the slideshow bar
// at the bottom center. The bar floats over the
// image and reserves nothing, so the image never resizes when controls come and go.
ViewerFrame {
    hue: 0.74; seed: 52; aspect: 1.45

    SlideshowBar {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 20
        position: "12 / 240"
    }
}
