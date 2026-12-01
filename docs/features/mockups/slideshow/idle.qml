import QtQuick
import Panbooru
import "../kit"

// Slideshow at rest: every control has faded; only the 2 px interval hairline along the window's
// bottom edge remains.
ViewerFrame {
    hue: 0.74; seed: 52; aspect: 1.45
    chrome.controlsShown: false

    // Window-bottom hairline that stays while everything else is hidden.
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width; height: 2
        color: "#14ffffff"
        Rectangle { width: parent.width * 0.4; height: 2; color: "#59ffffff" }
    }

}
