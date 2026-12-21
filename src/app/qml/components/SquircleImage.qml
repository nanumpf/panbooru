import QtQuick
import Panbooru

// Thumbnail clipped to the approved squircle corners, with an optional inset outline (the red
// favorite outline) that follows the same shape and never changes the tile size.
//
//   SquircleImage { width: 240; height: 160; source: Api.image("/api/media/x?recipe=thumb")
//                   outlined: post.favorite }
//
// `sourceSize` is passed through unchanged: set it (e.g. Qt.size(w*dpr, h*dpr)) to bound decode
// size. Without a source it is a plain squircle of `placeholderColor`.
Item {
    id: root

    property alias source: img.source
    property alias sourceSize: img.sourceSize
    property alias status: img.status
    property alias progress: img.progress
    property alias asynchronous: img.asynchronous
    property alias cache: img.cache
    property alias retainWhileLoading: img.retainWhileLoading
    property int fillMode: Image.PreserveAspectCrop
    property real radius: Theme.squircleRadius
    property color placeholderColor: Theme.tileBg
    property bool outlined: false
    property color outlineColor: Theme.favoriteOutline
    property real outlineWidth: Theme.favoriteOutlineWidth
    readonly property bool ready: img.status === Image.Ready

    implicitWidth: 160
    implicitHeight: 120

    Image {
        id: img
        visible: false
        anchors.fill: parent
        asynchronous: true
        cache: true
        fillMode: root.fillMode
        smooth: true
        mipmap: false
        autoTransform: true
    }

    SquircleEffect {
        anchors.fill: parent
        source: img
        radius: root.radius
        backgroundColor: root.placeholderColor
        outlineColor: root.outlineColor
        outlineWidth: root.outlined ? root.outlineWidth : 0
    }
}
