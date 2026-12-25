import QtQuick
import QtQuick.Window
import Panbooru

// A small square album cover (sidebar rows, album picker): the image cropped to fill, blurred
// when its post is blacklisted, and a quiet tile with the album icon while it loads or when there
// is none. Decoded once at max(2, device pixel ratio) times its size.
//
//   AlbumCover { width: 25; height: 25; source: CollectionData.faceSource(face)
//                blurred: CollectionData.faceBlurred(face) }
Item {
    id: root

    property string source
    property bool blurred: false
    property real radius: 6

    readonly property bool coverFailed: source !== "" && !blurred && sharp.status === Image.Error
    readonly property bool showsCover: source !== "" && (blurred || sharp.status === Image.Ready)
    readonly property Item fallbackIcon: placeholder
    readonly property real decodeScale: Math.max(2, Screen.devicePixelRatio)

    /// Requests a cover that failed to load once more; any other stays as it is.
    function retry() {
        if ((blurred ? blur.item?.status : sharp.status) !== Image.Error)
            return;
        _requested = false;
        _requested = true;
    }
    property bool _requested: true

    Rectangle {
        anchors.fill: parent
        visible: !root.showsCover
        radius: root.radius
        color: "#1b1e25"
        border.width: 1
        border.color: "#282c35"
    }
    SquircleImage {
        id: sharp
        objectName: "sharpCover"
        anchors.fill: parent
        visible: !root.blurred && status === Image.Ready
        radius: root.radius
        source: root.blurred || !root._requested ? "" : root.source
        // Fixed, not bound to the item's size: a size change would restart the load.
        sourceSize: Qt.size(Theme.navIconSlot * root.decodeScale, Theme.navIconSlot * root.decodeScale)
    }
    Loader {
        id: blur
        anchors.fill: parent
        active: root.source !== "" && root.blurred
        sourceComponent: BlurredCover {
            objectName: "blurredCover"
            radius: root.radius
            source: root._requested ? root.source : ""
        }
    }
    Icon {
        id: placeholder
        visible: !root.showsCover
        anchors.centerIn: parent
        name: "book-image"
        size: 14
        color: "#6e7482"
    }
}
