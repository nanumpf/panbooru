import QtQuick
import QtQuick.Effects
import Panbooru

// A cover face whose post is blacklisted (docs/features/tag-blacklist.md, "Covers"): the image
// decoded small, scaled up, blurred and dimmed inside the squircle. Album cards and the sidebar
// thumbnail draw it over (or instead of) the plain SquircleImage.
//
//   BlurredCover { anchors.fill: parent; radius: 14; source: url }
SquircleMask {
    id: root

    property url source
    readonly property int status: small.status
    radius: Theme.squircleRadius
    backgroundColor: "#191e27"

    Image {
        id: small
        anchors.fill: parent
        visible: false
        source: root.source
        sourceSize: Qt.size(32, 32)
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: true
        smooth: true
    }
    MultiEffect {
        anchors.fill: parent
        source: small
        blurEnabled: true
        blur: 1.0
        blurMax: 64
        autoPaddingEnabled: false
        saturation: -0.3
    }
    Rectangle { anchors.fill: parent; color: "#66101318" }
}
