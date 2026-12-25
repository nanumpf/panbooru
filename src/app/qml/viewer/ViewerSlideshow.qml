import QtQuick
import Panbooru

// The slideshow of one viewer (docs/features/slideshow.md): tells SlideshowController what is on
// screen and whether the next post is there, and does what it says. Fills the viewer; draws the
// bar, and the hairline that stays when the controls have gone.
//
// Paused by the details panel and by zoom (Play overrides that), by anything that opens over the
// viewer, and while the window is not on screen. Stopped by closing, and by another view,
// workspace or an emptied list. A blurred post is never the next one.
Item {
    id: root

    required property var viewer
    required property var stage
    /// The ⋮ menu of the phone layout is open.
    property bool menuOpen: false

    readonly property alias controller: controller
    readonly property bool active: controller.active
    /// Its controls are in use: they stay.
    readonly property bool barHovered: bar.hovered || bar.listOpen
    /// "12 / 240", "12" while the list may go on, "End" on the last post.
    readonly property string position: controller.ended ? qsTr("End")
        : endless ? String(viewer.index + 1)
        : qsTr("%1 / %2").arg(viewer.index + 1).arg(viewer.posts.length)
    /// The search may bring more posts than the list has.
    readonly property bool endless: !viewer.library && viewer.moreComing

    function start() {
        if (active)
            return;
        controller.start();
        _pick();
        // A video left paused plays from where it stands.
        if (stage.videoPlayable && !viewer.blurred && !stage.videoSurface.playing)
            stage.videoSurface.player.play();
    }
    function stop() {
        if (!active)
            return;
        // A video the user paused with the slideshow stays paused.
        if (controller.paused && !viewer.blurred)
            stage.videoSurface.forgetHold();
        controller.stop();
    }
    /// Play or pause; at the end it starts over from the first post.
    function toggle() {
        if (controller.ended)
            _goTo(ViewerLogic.nextShown(viewer.posts, -1, viewer.revealed, false));
        else
            controller.togglePause();
    }
    /// The bar's buttons. Past the last post of a collection, on to the first.
    readonly property bool canPrevious: viewer.neighborIndices.previous >= 0
    readonly property bool canNext: viewer.neighborIndices.next >= 0 || viewer.library && canPrevious
    function step(delta) {
        if (delta < 0 || viewer.neighborIndices.next >= 0)
            viewer.move(delta);
        else if (!controller.busy)
            _goTo(ViewerLogic.nextShown(viewer.posts, -1, viewer.revealed, false));
        viewer.revealControls(); // a step hides them
    }

    function _goTo(i) {
        const post = viewer.postAt(i);
        if (!post)
            return;
        if (viewer.current && post.id === viewer.current.id) {
            _restart();
            if (stage.videoPlayable && !viewer.blurred)
                stage.videoSurface.replay();
            return;
        }
        viewer.settleSwipe();
        viewer.direction = 1;
        stage.direction = 1;
        viewer.goTo(i);
    }
    function _restart() {
        _loop = 0;
        controller.restart();
        _pick();
    }

    // --- the next post ----------------------------------------------------------------------
    property var _next: null
    /// The open post is not in the list any more: the viewer is about to leave it. Without an index it
    /// stays open though the list hides it (_leaveGonePost), and the first of the list is next.
    property bool _lost: false
    /// Picks the post after index `from` (default: the open one).
    function _pick(from) {
        const here = viewer.current ? viewer.posts.findIndex(p => p && p.id === viewer.current.id) : -1;
        _lost = here < 0 && viewer.index >= 0;
        kept.sourceSize = ahead.sourceSize;
        kept.source = ahead.source;
        _next = _lost || !active ? null
            : viewer.postAt(ViewerLogic.nextShown(viewer.posts, from === undefined ? here : from,
                                                  viewer.revealed, viewer.library));
    }
    /// The list changed: the post picked stays the next one if it can.
    function _repick() {
        if (!active)
            return;
        const at = _next ? viewer.posts.findIndex(p => p && p.id === _next.id) : -1;
        if (at < 0 || ViewerLogic.isBlurred(viewer.posts[at], viewer.revealed))
            _pick();
    }
    readonly property bool _nextIsVideo: _next !== null && _next.kind === "video"
    readonly property bool _nextMoves: _next !== null && !_nextIsVideo
                                       && MediaLogic.isAnimatedMedia(_next.mediaType || "")
    readonly property string _nextStill: _next !== null ? stage.stillPath(_next) : ""
    /// An animated post is downloaded ahead: the media path it was asked for, and what came of it.
    readonly property string _nextFile: _nextMoves ? MediaLogic.mediaBaseFor(_next, viewer.library) : ""
    property string _fetched: ""
    property bool _fetchedOk: false
    on_NextFileChanged: {
        _fetched = "";
        const base = _nextFile;
        if (base)
            ViewerSupport.fetchToFile(base, function (url) {
                if (root._nextFile !== base)
                    return;
                root._fetchedOk = !!url;
                root._fetched = base;
            });
    }
    readonly property int nextState: {
        if (!_next)
            return _lost ? SlideshowController.NextLoading
                : endless ? SlideshowController.NextComing : SlideshowController.NoNext;
        if (viewer.current && _next.id === viewer.current.id)
            return SlideshowController.NextReady; // the only one: it repeats
        // Of a video only the poster is there ahead of time: it is gone to when it is due.
        if (_nextIsVideo)
            return MediaLogic.playable(_next.mediaType || "") ? SlideshowController.NextReady
                                                              : SlideshowController.NextFailed;
        if (_nextMoves)
            return _nextFile === "" ? SlideshowController.NextFailed
                : _fetched !== _nextFile ? SlideshowController.NextLoading
                : _fetchedOk ? SlideshowController.NextReady : SlideshowController.NextFailed;
        return _nextStill === "" || ahead.status === Image.Error ? SlideshowController.NextFailed
            : ahead.status === Image.Ready ? SlideshowController.NextReady
            : SlideshowController.NextLoading;
    }
    // The next still, decoded as the stage will want it (NeighborWarm in Viewer.qml).
    Image {
        id: ahead
        visible: false
        source: root._nextStill ? Api.image(root._nextStill) : ""
        asynchronous: true
        cache: true
        sourceSize: root._next ? Qt.size(Math.min(Math.max(root._next.width, 1), 4096),
                                         Math.min(Math.max(root._next.height, 1), 4096))
                               : Qt.size(0, 0)
    }

    // The one just gone to, until the stage has it: with nobody left to show it, it could be dropped
    // from the image cache and decoded again.
    Image {
        id: kept
        visible: false
        asynchronous: true
        cache: true
    }

    // --- the open post ----------------------------------------------------------------------
    readonly property string currentId: viewer.current ? String(viewer.current.id) : ""
    onCurrentIdChanged: if (active && currentId !== "") _restart()

    /// How far the first loop of an animated post has come.
    property real _loop: 0
    readonly property int _frame: stage.animation.currentFrame
    on_FrameChanged: _loop = Math.max(_loop, (_frame + 1) / Math.max(1, stage.animation.frameCount))

    SlideshowController {
        id: controller
        intervalMs: Prefs.slideshowInterval * 1000
        videosToEnd: Prefs.slideshowVideosToEnd
        longestVideoMs: Prefs.slideshowLongestVideo * 1000
        // A blurred post counts as shown as it is.
        shown: root.viewer.current !== null
               && (root.viewer.blurred || root.stage.ready
                   && (!root.stage.isVideo || !root.stage.videoSurface.waiting && root.stage.player.hasFrame))
        failed: !root.viewer.blurred && (root.stage.failed || root.stage.unsupported)
        video: root.stage.videoPlayable && !root.viewer.blurred
        position: root.stage.player.position
        duration: root.stage.player.duration
        loopProgress: root.stage.animated && !root.viewer.blurred && root.stage.animation.frameCount > 1
                      ? root._loop : 1
        next: root.nextState
        count: root.viewer.posts.length
        holds: (root.viewer.panelOpen && !Shell.compact ? 1 : 0)
               + (!root.stage.isVideo && !root.stage.zoom.atBaseline ? 2 : 0)
        blocked: root.viewer.albumOpen || root.viewer.detailsAsSheet || root.menuOpen || bar.listOpen
                 || ImageLookup.open || root._offScreen
        busy: root.viewer.morphPhase !== "" || root.viewer.closing || root.viewer.removing
              || root.viewer.swipeMoving || root.viewer.swipeStep !== 0
        onAdvance: root._goTo(root._next ? root.viewer.posts.findIndex(p => p && p.id === root._next.id) : -1)
        onSkipNext: if (root._next) root._pick(root.viewer.posts.findIndex(p => p && p.id === root._next.id))
        onMoreWanted: root.viewer.keepLoadingRequested()
        onGaveUp: noMorePosts => root.viewer.notify(
            noMorePosts ? qsTr("Slideshow stopped: more posts could not be loaded.")
                        : qsTr("Slideshow stopped: the posts could not be shown."))
        // On a phone, controls that a tap left up go once it plays (as over a playing video).
        onRunningChanged: if (running && Shell.compact && root.viewer.controlsShown) root.viewer.revealControls()
    }
    Connections {
        target: root.stage.videoSurface
        function onEnded() { controller.videoEnded(); }
    }

    // --- its surroundings -------------------------------------------------------------------
    readonly property bool _offScreen: {
        const w = root.Window.window;
        return Qt.application.state === Qt.ApplicationSuspended || Qt.application.state === Qt.ApplicationHidden
            || w !== null && (w.visibility === Window.Minimized || w.visibility === Window.Hidden);
    }
    readonly property string _place: [viewer.viewKey, Workspace.currentId, Workspace.safeMode].join("\n")
    on_PlaceChanged: stop()
    Connections {
        target: root.viewer
        function onClosingChanged() { if (root.viewer.closing) root.stop(); }
        function onPostsChanged() { root.viewer.posts.length === 0 ? root.stop() : root._repick(); }
        function onIndexChanged() { root._repick(); }
        function onRevealedChanged() { root._repick(); }
        // Fullscreen entered meanwhile is a layer of its own: Escape still stops this first.
        function onFullscreenChanged() { Qt.callLater(root._layer); }
    }
    QtObject { id: layerOwner }
    function _layer() {
        if (active)
            Layers.push(layerOwner, () => root.stop());
        else
            Layers.remove(layerOwner);
    }
    onActiveChanged: {
        _layer();
        if (!active) {
            _next = null;
            kept.source = "";
        }
    }
    Component.onDestruction: Layers.remove(layerOwner)

    // --- drawn ------------------------------------------------------------------------------
    SlideshowBar {
        id: bar
        show: root
        shown: root.active && root.viewer.morphPhase === "" && !root.viewer.closing
               && (root.viewer.controlsShown || root.barHovered)
        x: Math.round((root.width - root.viewer.reserved - width) / 2)
        // A video's bar keeps its place at the bottom.
        y: root.height - height - 20 - root.SafeArea.margins.bottom
           - (root.stage.videoPlayable && !root.viewer.blurred ? root.viewer.videoBarHeight + 8 : 0)
        onListClosed: root.viewer.forceActiveFocus()
    }
    Rectangle {
        objectName: "slideshowHairline"
        visible: root.active && !bar.shown && !controller.ended && root.viewer.morphPhase === ""
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.SafeArea.margins.bottom
        width: Math.round(root.width * controller.progress)
        height: 2
        color: "#59ffffff"
    }
}
