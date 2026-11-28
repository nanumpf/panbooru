import QtQuick
import Panbooru

// Dev harness (PANBOORU_VIEWER_TEST=<query>): signs in when needed, loads Gelbooru search results
// through the server and shows the viewer over them.
Item {
    id: root
    property var posts: []
    property int idx: panbooruViewerTest.index
    property string status: qsTr("Loading…")

    function search() {
        Api.call("POST", "/api/source/gelbooru/search", { query: panbooruViewerTest.query, page: 0 }, function (r) {
            if (r.ok) {
                root.posts = r.data.posts;
                root.status = "";
            } else {
                root.status = r.message || "search failed";
            }
        });
    }
    Component.onCompleted: {
        Api.callQuiet("GET", "/api/auth/session", undefined, function (s) {
            if (s.ok && s.data && s.data.authenticated)
                root.search();
            else
                Api.callQuiet("POST", "/api/auth/login", { password: panbooruViewerTest.password }, function (l) {
                    if (l.ok) root.search(); else root.status = l.message || "login failed";
                });
        });
    }

    Rectangle { anchors.fill: parent; color: Theme.background; visible: root.posts.length === 0 }
    Text { anchors.centerIn: parent; text: root.status; color: Theme.text; visible: root.posts.length === 0 }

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
                else if (a === "next") v.move(1, false);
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
