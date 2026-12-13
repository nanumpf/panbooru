import QtQuick
import Panbooru

// The neighbor that slides in beside the stage during a trackpad swipe, and stands in for it
// after the swipe lands until the stage has the new post on screen. Stills sit in the box the
// stage will give them at the initial zoom and load the same URL the stage and the viewer's
// prefetch use, so the decoded image is shared; videos and animated posts show the thumbnail.
Item {
    id: root

    property var post: null
    property bool library: false
    /// The stage, for `stillPath` (the URL it loads first).
    property ViewerStage stage: null
    /// The fit area: the stage width minus the open panel, and its height.
    property real areaWidth: 1
    property real areaHeight: 1
    property real videoBarSpace: 84

    readonly property bool isVideo: post !== null && post.kind === "video"
    readonly property string mediaBase: post ? MediaLogic.mediaBaseFor(post, library) : ""
    readonly property string thumbUrl: post && mediaBase ? Api.image(MediaLogic.thumbPath(post, library)) : ""
    readonly property string stillPath: post && stage ? stage.stillPath(post) : ""
    readonly property real pw: post ? Math.max(post.width, 1) : 1
    readonly property real ph: post ? Math.max(post.height, 1) : 1

    ZoomController {
        id: fit
        imageWidth: root.pw
        imageHeight: root.ph
        areaWidth: Math.max(1, root.areaWidth)
        areaHeight: Math.max(1, root.areaHeight)
    }

    // Still or animated: the box the stage fits it into.
    Item {
        visible: !root.isVideo && root.post !== null
        x: fit.imageLeft
        y: fit.imageTop
        width: fit.displayWidth
        height: fit.displayHeight

        Image {
            anchors.fill: parent
            source: root.isVideo ? "" : root.thumbUrl
            fillMode: Image.Stretch
            sourceSize: Qt.size(320, 320)
            visible: still.status !== Image.Ready
        }
        Image {
            id: still
            anchors.fill: parent
            source: root.stillPath ? Api.image(root.stillPath) : ""
            asynchronous: true
            cache: true
            smooth: true
            fillMode: Image.Stretch
            // Same as the stage's first image, so the cache serves the warmed copy.
            sourceSize: Qt.size(Math.min(root.pw, 4096), Math.min(root.ph, 4096))
        }
    }

    // Video: its poster, fitted into the video area above the bar.
    Image {
        visible: root.isVideo
        width: Math.max(1, root.areaWidth)
        height: Math.max(1, root.areaHeight - root.videoBarSpace)
        source: root.isVideo ? root.thumbUrl : ""
        fillMode: Image.PreserveAspectFit
        sourceSize: Qt.size(320, 320)
    }
}
