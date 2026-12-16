import QtQuick
import Panbooru

// Dev harness (PANBOORU_VIEWER_TEST=<query>): loads Gelbooru search results
// through the backend and shows the viewer over them.
Item {
    id: root
    property var posts: []
    property int idx: panbooruViewerTest.index
    property string status: qsTr("Loading…")

    Connections {
        target: SourceController
        function onSearchFinished(token, ok, posts, total, message) {
            if (token !== root.token) return;
            if (ok) {
                root.posts = posts;
                root.status = "";
            } else {
                root.status = message || "search failed";
            }
        }
    }
    property int token: -1
    Component.onCompleted: token = SourceController.search(panbooruViewerTest.query, 0)

    Rectangle { anchors.fill: parent; color: Theme.background; visible: root.posts.length === 0 }
    Text { textFormat: Text.PlainText; anchors.centerIn: parent; text: root.status; color: Theme.text; visible: root.posts.length === 0 }

    // PANBOORU_VIEWER_ACTIONS="panel,zoom,next,controls" runs these once the image is ready (screenshots).
    Timer {
        interval: 3500
        running: viewerLoader.item !== null
        onTriggered: {
            const v = viewerLoader.item;
            for (const a of String(panbooruViewerTest.actions).split(",")) {
                if (a === "panel") v.toggleDetails();
                else if (a === "zoom") v.stage.zoom.doubleClick(v.width / 2, v.height / 2);
                else if (a === "zoom2") v.stage.zoom.doubleClick(v.width / 2, v.height / 2);
                else if (a === "next") v.move(1);
                else if (a === "controls") v.revealControls();
                else if (a === "seek") v.stage.videoSurface.seekBy(20);
            }
        }
    }
    Loader {
        id: viewerLoader
        anchors.fill: parent
        active: root.posts.length > 0
        sourceComponent: Viewer {
            posts: root.posts
            index: root.idx
            source: "gelbooru"
            viewKey: "harness"
            onIndexMoved: i => root.idx = i
            onCloseRequested: root.idx = root.idx
            onTagActivated: (tag, mode) => console.log("tag", tag, mode)
        }
    }
}
