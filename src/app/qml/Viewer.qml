import QtQuick
import QtQuick.Controls.Basic
import Panbooru
import "viewer"

// The media viewer: an overlay that fills its parent (explore and collection pages host it with a
// Loader over the gallery).
//
//   Viewer {
//       posts: [...]; index: 3; source: "gelbooru" | "favorites" | "album"; albumId: ""; viewKey: view.id
//       onIndexMoved: i => index = i     // the viewer follows on its own if the host does not
//       onCloseRequested: ...            // back button, Escape (via Layers)
//       onLoadMoreRequested: ...         // within a few posts of the end of `posts`
//       onTagActivated: (tag, mode, anchor) => ...   // mode: "replace" | "append" | "branch"
//       onRemoved: id => ...             // album/favorites removal succeeded (Cmd/Ctrl+Backspace)
//   }
//
// Files: viewer/ViewerStage (artwork, zoom/pan input), ViewerChrome (back, icon bar, edge buttons),
// SidePanel (DetailsPanel + TagPanel), VideoBar, VideoSurface, ViewerBackdrop.
// Keyboard: arrows/A/D navigate (even zoomed), F fullscreen, I details, W favorite,
// S album (Shift+S full picker), Space/J/L video, Cmd/Ctrl+Backspace remove (album/favorites).
FocusScope {
    id: root

    property var posts: []
    property int index: 0
    property string source: "gelbooru"
    property string albumId: ""
    property string viewKey: ""
    /// The gallery under the viewer (Gallery: tileItem(id)). Its tiles are the open/close morph's
    /// origin and destination; without it the viewer just appears and fades out.
    property Item gallery: null
    /// The host page, which still gets the keys the viewer leaves alone (it sits in the window-wide
    /// viewer layer, outside the page's item tree).
    property var keyForward: []
    Keys.forwardTo: keyForward

    signal closeRequested()
    signal indexMoved(int index)
    signal loadMoreRequested()
    signal tagActivated(string tag, string mode, var anchor)
    signal removed(string id)

    readonly property bool library: source !== "gelbooru"
    readonly property bool fullscreen: Window.window !== null && Window.window.visibility === Window.FullScreen
    readonly property alias stage: stage
    property var current: null
    property int direction: 1
    property bool controlsShown: true
    property bool panelOpen: false
    property real panelWidth: 310
    property bool resizing: false
    property real reserved: panelOpen ? panelWidth : 0
    property var tagGroups: []
    property real probedSize: -1
    property bool albumOpen: false
    property int favTick: 0
    property string fallbackFavId: ""
    property bool removing: false
    property int _prevVisibility: Window.Windowed

    Behavior on reserved { enabled: !root.resizing; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

    focus: true
    clip: true

    // --- current post ------------------------------------------------------------------------
    function postAt(i) { return i >= 0 && i < posts.length ? posts[i] : null; }
    function indexOfId(id) {
        for (let i = 0; i < posts.length; ++i)
            if (posts[i].id === id) return i;
        return -1;
    }
    function showIndex(i) {
        const p = postAt(i);
        if (!p || (current && current.id === p.id))
            return;
        if (stage.videoPlayable)
            stage.videoSurface.remember();
        stage.hold();
        current = p;
        // Hosts may hand over `posts` and `gallery` right after creation (Loader.onLoaded), so the
        // open morph is decided once the first post is known and the current call stack is done.
        if (_enterPending) {
            _enterPending = false;
            Qt.callLater(beginEnter);
        }
        probedSize = -1;
        onCurrentShown();
    }
    onIndexChanged: showIndex(index)
    onPostsChanged: {
        if (!current) {
            showIndex(index);
            return;
        }
        const i = indexOfId(current.id);
        if (i >= 0 && i !== index && !removing)
            indexMoved(i);
    }
    Component.onCompleted: {
        // The details panel always starts closed; only its width is remembered.
        panelOpen = false;
        panelWidth = ViewerSupport.panelWidth(viewKey);
        showIndex(index);
        pushLayers();
        forceActiveFocus();
        revealControls();
    }
    onViewKeyChanged: {
        panelWidth = ViewerSupport.panelWidth(viewKey);
    }
    Component.onDestruction: {
        _alive = false;
        setTileHidden(null);
        if (stage.videoPlayable)
            stage.videoSurface.remember();
        if (fullscreen && _weEnteredFullscreen)
            setFullscreen(false);
        removeLayers();
    }

    function onCurrentShown() {
        albumOpen = false;
        refreshTags();
        probeFileSize();
        lookupFallbackFavorite();
        prefetch();
        if (index >= posts.length - 6 && posts.length > 0)
            loadMoreRequested();
    }

    function move(delta, keyboard) {
        if (!current || removing || morphPhase !== "" || closing)
            return;
        const at = indexOfId(current.id);
        const next = postAt(at + delta);
        if (!next)
            return;
        direction = delta > 0 ? 1 : -1;
        stage.direction = direction;
        goTo(at + delta);
        if (keyboard)
            hideControls();
    }
    function goTo(i) {
        showIndex(i);
        indexMoved(i);
        // A host that does not update `index` must not leave the viewer stuck.
        if (root.index !== i)
            root.index = i;
    }

    // --- prefetch / tags ----------------------------------------------------------------------
    function prefetch() {
        if (!current)
            return;
        const plan = MediaLogic.neighborWarmPlan(posts, current.id, direction, library);
        for (const entry of plan) {
            ViewerSupport.ensureTags(entry.tags);
            ViewerSupport.warm(MediaLogic.claimWarm(entry.requests));
        }
    }
    function refreshTags() {
        if (!current) {
            tagGroups = [];
            return;
        }
        ViewerSupport.ensureTags(current.tags);
        tagGroups = MediaLogic.groupTags(current.tags, ViewerSupport.tagMeta(current.tags));
    }
    Connections {
        target: ViewerSupport
        function onTagsChanged() { root.refreshTags(); }
    }
    function probeFileSize() {
        if (!current || !panelOpen || typeof current.fileSize === "number")
            return;
        const id = current.id;
        ViewerSupport.probeSize(stage.mediaBase, function (bytes) {
            if (root.current && root.current.id === id)
                root.probedSize = bytes;
        });
    }
    onPanelOpenChanged: probeFileSize()
    // Remote posts carry no size; it becomes known once the viewer has downloaded the original.
    Connections {
        target: stage
        function onOriginalOnDiskChanged() {
            if (stage.originalOnDisk)
                root.probeFileSize();
        }
    }

    // --- favorites / albums / download ---------------------------------------------------------
    readonly property bool hasFavorites: typeof Favorites !== "undefined"
    Connections {
        target: root.hasFavorites ? Favorites : null
        ignoreUnknownSignals: true
        function onChanged() { root.favTick++; }
    }
    function isFavorite() {
        favTick;
        if (!current)
            return false;
        if (hasFavorites)
            return Favorites.isFavorite(current);
        return source === "favorites" || fallbackFavId !== "";
    }
    function lookupFallbackFavorite() {
        fallbackFavId = "";
        if (hasFavorites || !current || source === "favorites")
            return;
        const id = current.id;
        FavoritesController.lookup([String(current.remoteId || id)], function (r) {
            if (r.ok && root.current && root.current.id === id && r.data.favorites && r.data.favorites.length)
                root.fallbackFavId = r.data.favorites[0].itemId;
        });
    }
    function toggleFavorite() {
        if (!current)
            return;
        if (hasFavorites) {
            Favorites.toggle(current, function () {});
            return;
        }
        const p = current;
        if (fallbackFavId) {
            const old = fallbackFavId;
            fallbackFavId = "";
            FavoritesController.remove(old, function (r) {
                if (!r.ok) { root.fallbackFavId = old; root.notify(r.message); }
            });
        } else {
            fallbackFavId = "pending";
            FavoritesController.add(p, function (r) {
                if (r.ok) root.fallbackFavId = r.data.itemId;
                else { root.fallbackFavId = ""; root.notify(r.message); }
            });
        }
    }
    function notify(message) {
        Toasts.show(message || qsTr("Something went wrong."), { tone: "info" });
    }
    function toggleAlbum(full) {
        if (!current)
            return;
        if (typeof AlbumPicker === "undefined" && !_pickerComponent())
            return notify(qsTr("Album picker is not available yet."));
        const picker = _picker();
        if (picker && picker.opened) {
            picker.close();
            albumOpen = false;
            return;
        }
        if (picker) {
            picker.openFor(chrome.albumButton, [current]);
            albumOpen = true;
        }
    }
    property var _pickerObj: null
    function _pickerComponent() {
        const c = Qt.createComponent("Panbooru", "AlbumPicker");
        return c.status === Component.Ready ? c : null;
    }
    function _picker() {
        if (!_pickerObj) {
            const c = _pickerComponent();
            if (c) {
                _pickerObj = c.createObject(root);
                if (_pickerObj && _pickerObj.closed)
                    _pickerObj.closed.connect(function () { root.albumOpen = false; });
            }
        }
        return _pickerObj;
    }
    function download() {
        if (!current)
            return;
        const types = { "image/jpeg": ".jpg", "image/png": ".png", "image/gif": ".gif", "image/webp": ".webp",
                        "video/mp4": ".mp4", "video/webm": ".webm" };
        const name = (current.remoteId || current.id) + (types[current.mediaType] || "");
        Api.download(stage.mediaBase + "?download=1", name, function (r) {
            if (!r.ok)
                root.notify(r.message || qsTr("Download failed."));
        });
    }
    function openExternal() {
        if (current)
            Qt.openUrlExternally("https://gelbooru.com/index.php?page=post&s=view&id=" + Api.encode(current.remoteId || current.id));
    }

    // --- removal (album / favorites), section 26 ----------------------------------------------
    function removeCurrent() {
        if (!library || !current || removing)
            return;
        const id = current.id;
        const at = indexOfId(id);
        const nextPost = postAt(at + 1) || postAt(at - 1);
        const nextId = nextPost ? nextPost.id : "";
        removing = true;
        const done = function (r) {
            if (!r.ok) {
                root.removing = false;
                root.notify(r.message);
                return;
            }
            departure.start(stage);
            root.direction = nextPost && at + 1 < root.posts.length ? 1 : -1;
            stage.direction = root.direction;
            root.removed(id);
            Qt.callLater(function () {
                root.removing = false;
                const i = nextId ? root.indexOfId(nextId) : -1;
                if (i < 0) {
                    root.requestClose();
                    return;
                }
                root.current = null;
                root.goTo(i);
            });
        };
        if (source === "album")
            AlbumsController.removeItem(albumId, id, done);
        else
            FavoritesController.remove(id, done);
    }

    // --- details panel --------------------------------------------------------------------------
    function toggleDetails() {
        panelOpen = !panelOpen;
    }
    function setPanelWidth(w) {
        panelWidth = w;
        ViewerSupport.setPanelWidth(viewKey, Math.round(w));
    }

    // --- fullscreen and Escape layers --------------------------------------------------------------
    property bool _weEnteredFullscreen: false
    function setFullscreen(on) {
        const w = Window.window;
        if (!w)
            return;
        if (on) {
            _prevVisibility = w.visibility === Window.FullScreen ? Window.Windowed : w.visibility;
            w.visibility = Window.FullScreen;
            _weEnteredFullscreen = true;
        } else {
            w.visibility = _prevVisibility === Window.Hidden ? Window.Windowed : _prevVisibility;
            _weEnteredFullscreen = false;
        }
    }
    function toggleFullscreen() { setFullscreen(!fullscreen); }

    readonly property bool hasLayers: typeof Layers !== "undefined"
    readonly property bool hasShortcuts: typeof Shortcuts !== "undefined"
    QtObject { id: fsOwner }
    onFullscreenChanged: {
        if (!hasLayers)
            return;
        if (fullscreen)
            Layers.push(fsOwner, function () { root.setFullscreen(false); });
        else
            Layers.remove(fsOwner);
    }
    function pushLayers() {
        if (hasLayers)
            Layers.push(root, function () { root.requestClose(); });
    }
    function removeLayers() {
        if (hasLayers) {
            Layers.remove(root);
            Layers.remove(fsOwner);
        }
    }

    // --- controls fade / cursor ---------------------------------------------------------------------
    function revealControls() {
        controlsShown = true;
        hideTimer.restart();
    }
    function hideControls() {
        controlsShown = false;
        hideTimer.stop();
    }
    Timer {
        id: hideTimer
        interval: 2200
        onTriggered: {
            if (root.albumOpen || chrome.pointerOverControls || videoBar.hovered)
                hideTimer.restart();
            else
                root.controlsShown = false;
        }
    }
    HoverHandler {
        onPointChanged: root.revealControls()
    }

    // --- keyboard ------------------------------------------------------------------------------------
    function focusedText() {
        const f = Window.activeFocusItem;
        return f !== null && f !== undefined && /Text(Input|Edit|Field|Area)|ComboBox|SpinBox/.test(String(f));
    }
    function focusedSlider() {
        const f = Window.activeFocusItem;
        return f !== null && f !== undefined && /Slider/.test(String(f));
    }
    function matches(event, id, plainKey) {
        if (typeof Shortcuts !== "undefined") {
            try {
                return Shortcuts.matches(event, id);
            } catch (e) {
            }
        }
        return plainKey !== undefined && event.key === plainKey
            && !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier | Qt.ShiftModifier));
    }
    Keys.onPressed: event => {
        if (focusedText())
            return;
        const k = event.key;
        const mods = event.modifiers;
        let handled = true;
        if (k === Qt.Key_Escape) {
            // With the shell, Escape arrives through Layers.closeTop(); this is the standalone path.
            if (hasLayers)
                handled = false;
            else if (albumOpen && _pickerObj)
                _pickerObj.close();
            else if (fullscreen)
                setFullscreen(false);
            else
                requestClose();
        } else if (matches(event, "remove")) {
            removeCurrent();
        } else if (!focusedSlider() && (matches(event, "previous", Qt.Key_Left) || (!hasShortcuts && matches(event, "previous", Qt.Key_A)))) {
            move(-1, true);
        } else if (!focusedSlider() && (matches(event, "next", Qt.Key_Right) || (!hasShortcuts && matches(event, "next", Qt.Key_D)))) {
            move(1, true);
        } else if (event.isAutoRepeat) {
            handled = false;
        } else if (matches(event, "favorite", Qt.Key_W)) {
            toggleFavorite();
        } else if (matches(event, "album", Qt.Key_S)) {
            toggleAlbum(false);
        } else if (k === Qt.Key_S && (mods & Qt.ShiftModifier) && !(mods & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))) {
            toggleAlbum(true);
        } else if (matches(event, "fullscreen", Qt.Key_F)) {
            toggleFullscreen();
        } else if (matches(event, "details", Qt.Key_I)) {
            toggleDetails();
        } else if (stage.videoPlayable && matches(event, "seek-back", Qt.Key_J)) {
            stage.videoSurface.seekBy(-10);
        } else if (stage.videoPlayable && matches(event, "seek-forward", Qt.Key_L)) {
            stage.videoSurface.seekBy(10);
        } else if (stage.videoPlayable && matches(event, "play", Qt.Key_Space)) {
            stage.videoSurface.togglePlayback();
        } else {
            handled = false;
        }
        event.accepted = handled;
        if (handled)
            revealControls();
    }
    // Space on a focused button must activate the button, not toggle playback: buttons take
    // TabFocus only, so mouse clicks leave the viewer focused.

    // --- open / close morph ------------------------------------------------------------------------
    // Shared-element flight between the gallery tile and the fitted artwork (web viewer-morph.ts):
    // a squircle-clipped, cover-cropped copy of the image flies from the tile box to the displayed
    // image box (420 ms, cubic-bezier(0.16, 1, 0.3, 1)) while the black veil, the blurred backdrop
    // and the top chrome fade in and the sidebar slides out. On landing the stage shows beneath the
    // layer, which fades out over 200 ms. Close plays it backwards onto the (live) tile.
    property bool _alive: true
    property string morphPhase: ""          // "" | "enter" | "leave"
    property bool closing: false
    /// True while the viewer is opaque over the gallery: the gallery may hide its own chrome
    /// (search row, dock) only then, so it shows through the open and close morphs.
    readonly property bool coversGallery: !closing && morphPhase === "" && veil >= 1
    property bool _enterPending: true
    /// Behaviors on the veil, backdrop and chrome are off until the open is decided, so the first
    /// frame does not animate from defaults.
    property bool motion: false
    property bool chromeIn: false
    property real veil: 0
    property bool backdropIn: false
    property var _morphFrom: null
    property var _morphTo: null
    property real morphT: 0
    property Item _hiddenTile: null
    readonly property bool reducedMotion: typeof ViewerSupport.reducedMotion === "function" && ViewerSupport.reducedMotion()

    function setTileHidden(tile) {
        if (_hiddenTile && _hiddenTile !== tile)
            _hiddenTile.opacity = 1;
        _hiddenTile = tile;
        if (tile)
            tile.opacity = 0;
    }
    function tileFor(post) {
        if (!gallery || !post || typeof gallery.tileItem !== "function")
            return null;
        const tile = gallery.tileItem(post.id);
        if (!tile || tile.width < 1 || tile.height < 1 || !tile.visible)
            return null;
        return tile;
    }
    function tileRect(tile) {
        const p = tile.mapToItem(root, 0, 0);
        const r = { left: p.x, top: p.y, width: tile.width, height: tile.height };
        // A tile scrolled out of the gallery's viewport is no landing spot.
        const g = gallery.mapToItem(root, 0, 0);
        if (r.top + r.height < g.y || r.top > g.y + gallery.height || r.width < 1)
            return null;
        return r;
    }
    function displayRect() {
        const r = stage.displayRect();
        return r.width >= 1 && r.height >= 1 ? r : null;
    }
    /// Sharp still for the flying layer when it is already decoded (shares the stage's pixmap).
    function morphSharp() {
        if (!stage.post || stage.isVideo || stage.animated)
            return { source: "", size: Qt.size(0, 0) };
        return { source: stage.fgSource, size: Qt.size(Math.min(stage.pw, 4096), Math.min(stage.ph, 4096)) };
    }

    function beginEnter() {
        if (!_alive || closing)
            return;
        const tile = tileFor(current);
        const from = tile && !reducedMotion ? tileRect(tile) : null;
        const to = from ? displayRect() : null;
        if (!from || !to) {
            finishEnter(true);
            return;
        }
        // Start state, set while the Behaviors are still off: the gallery shows through, the
        // chrome waits above the top edge and the tile's own decoded thumb stands in for it.
        setTileHidden(tile);
        morphThumb.sourceSize = tile.thumbSize;
        morphThumb.source = tile.thumbSource;
        const sharp = morphSharp();
        morphSharpImage.sourceSize = sharp.size;
        morphSharpImage.source = sharp.source;
        _morphFrom = from;
        _morphTo = to;
        morphT = 0;
        morphPhase = "enter";
        // Flight, veil, backdrop and chrome start together on the next frame.
        enterStart.start();
    }
    Timer {
        id: enterStart
        interval: 0
        onTriggered: {
            if (!root._alive || root.closing)
                return;
            root.motion = true;
            root.chromeIn = true;
            root.veil = 1;
            root.backdropIn = true;
            morphAnim.from = 0;
            morphAnim.to = 1;
            morphAnim.restart();
        }
    }
    function finishEnter(snap) {
        setTileHidden(null);
        stage.mediaHidden = false;
        chromeIn = true;
        veil = 1;
        backdropIn = true;
        motion = true;
        if (snap) {
            morphPhase = "";
            return;
        }
        handoff.restart();
    }

    function requestClose() {
        if (closing)
            return;
        if (fullscreen && _weEnteredFullscreen)
            setFullscreen(false);
        enterStart.stop();
        morphAnim.stop();
        handoff.stop();
        morphLayer.opacity = 1;
        if (_pickerObj && _pickerObj.opened)
            _pickerObj.close();
        albumOpen = false;
        closing = true;
        chromeIn = false;
        hideControls();
        if (reducedMotion) {
            setTileHidden(null);
            closeRequested();
            return;
        }
        const tile = tileFor(current);
        const to = tile ? tileRect(tile) : null;
        const from = displayRect();
        stage.mediaHidden = true;
        veil = 0;
        backdropIn = false;
        if (!to || !from) {
            setTileHidden(null);
            morphPhase = "";
            closeFade.start();
            return;
        }
        setTileHidden(tile);
        const sharp = morphSharp();
        morphThumb.source = stage.thumbUrl;
        morphSharpImage.sourceSize = sharp.size;
        morphSharpImage.source = stage.ready ? sharp.source : "";
        _morphFrom = to;      // t = 0 is the tile, t = 1 the displayed image
        _morphTo = from;
        morphPhase = "leave";
        morphAnim.from = 1;
        morphAnim.to = 0;
        morphAnim.restart();
    }
    Timer {
        id: closeFade
        interval: Theme.viewerMorphMs
        onTriggered: root.closeRequested()
    }

    NumberAnimation {
        id: morphAnim
        target: root
        property: "morphT"
        duration: Theme.viewerMorphMs
        easing.type: Easing.BezierSpline
        easing.bezierCurve: Theme.viewerMorphCurve
        onFinished: {
            if (!root._alive)
                return;
            if (root.morphPhase === "enter") {
                root.finishEnter(false);
            } else if (root.morphPhase === "leave") {
                root.setTileHidden(null);
                root.morphPhase = "";
                root.closeRequested();
            }
        }
    }
    NumberAnimation {
        id: handoff
        target: morphLayer
        property: "opacity"
        from: 1; to: 0
        duration: 200
        easing.type: Easing.OutQuad
        onFinished: {
            root.morphPhase = "";
            morphLayer.opacity = 1;
        }
    }

    // --- layers ----------------------------------------------------------------------------------------
    component MorphNumber: NumberAnimation {
        duration: Theme.viewerMorphMs
        easing.type: Easing.BezierSpline
        easing.bezierCurve: Theme.viewerMorphCurve
    }

    // Black veil: fades in with the open flight so the gallery shows through, out on close.
    Rectangle {
        anchors.fill: parent
        color: "black"
        opacity: root.veil
        Behavior on opacity { enabled: root.motion; MorphNumber {} }
    }

    ViewerBackdrop {
        anchors.fill: parent
        source: stage.backdropUrl
        opacity: root.backdropIn ? 1 : 0
        Behavior on opacity { enabled: root.motion; MorphNumber {} }
    }

    ViewerStage {
        id: stage
        anchors.fill: parent
        // Hidden until the open is decided (the morph layer or finishEnter reveals it).
        mediaHidden: true
        post: root.current
        library: root.library
        reservedRight: root.reserved
        cursorHidden: !root.controlsShown && !chrome.pointerOverControls
        onFullscreenToggle: root.toggleFullscreen()
        onInteracted: root.revealControls()
    }

    // The flying copy of the artwork for the open/close morph.
    Item {
        id: morphLayer
        visible: root.morphPhase !== "" && root._morphFrom !== null && root._morphTo !== null
        readonly property var a: root._morphFrom || { left: 0, top: 0, width: 0, height: 0 }
        readonly property var b: root._morphTo || a
        readonly property real t: root.morphT
        x: a.left + (b.left - a.left) * t
        y: a.top + (b.top - a.top) * t
        width: Math.max(1, a.width + (b.width - a.width) * t)
        height: Math.max(1, a.height + (b.height - a.height) * t)
        readonly property real cornerRadius: Theme.tileRadius * (1 - t)

        SquircleImage {
            id: morphThumb
            anchors.fill: parent
            radius: morphLayer.cornerRadius
            sourceSize: Qt.size(320, 320)
        }
        // The sharper still fades in over the thumb once it is decoded (never pops).
        SquircleImage {
            id: morphSharpImage
            anchors.fill: parent
            radius: morphLayer.cornerRadius
            placeholderColor: "transparent"
            opacity: ready ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 240; easing.type: Easing.OutQuad } }
        }
    }

    // Outgoing image after a removal: downward drift, slight tilt and shrink, fade (480 ms).
    Item {
        id: departure
        anchors.fill: parent
        visible: false
        property alias src: depImage.source
        function start(stageItem) {
            depImage.source = stageItem.fgSource;
            box.x = stageItem.zoom.imageLeft;
            box.y = stageItem.zoom.imageTop;
            box.width = stageItem.zoom.displayWidth;
            box.height = stageItem.zoom.displayHeight;
            visible = true;
            anim.restart();
        }
        Item {
            id: box
            transformOrigin: Item.Bottom
            Image { id: depImage; anchors.fill: parent; fillMode: Image.Stretch }
        }
        ParallelAnimation {
            id: anim
            NumberAnimation { target: box; property: "y"; from: box.y; to: box.y + 90; duration: 480; easing.type: Easing.OutCubic }
            NumberAnimation { target: box; property: "rotation"; from: 0; to: 4; duration: 480 }
            NumberAnimation { target: box; property: "scale"; from: 1; to: 0.94; duration: 480 }
            NumberAnimation { target: box; property: "opacity"; from: 1; to: 0; duration: 480 }
            onFinished: { departure.visible = false; box.rotation = 0; box.scale = 1; box.opacity = 1; }
        }
    }

    // Loading ring and failed-load retry.
    Timer { id: spinDelay; interval: 220; onTriggered: root.showSpinner = true }
    property bool showSpinner: false
    Connections {
        target: stage
        function onLoadingChanged() {
            if (stage.loading)
                spinDelay.restart();
            else {
                spinDelay.stop();
                root.showSpinner = false;
            }
        }
    }
    Rectangle {
        visible: root.showSpinner && stage.loading && !stage.mediaHidden
        x: (parent.width - root.reserved) / 2 - 26
        y: parent.height / 2 - 26
        width: 52; height: 52; radius: 16
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        Spinner { anchors.centerIn: parent; size: 22 }
    }
    IconButton {
        visible: stage.failed && !stage.mediaHidden
        x: (parent.width - root.reserved) / 2 - width / 2
        y: parent.height / 2 - height / 2
        iconName: "retry"
        label: qsTr("Retry")
        iconColor: "white"
        onClicked: { stage.retry(); root.forceActiveFocus(); }
    }

    ViewerChrome {
        id: chrome
        anchors.fill: parent
        controlsShown: root.controlsShown
        panelOpen: root.panelOpen
        canPrev: root.indexOfId(root.current ? root.current.id : "") > 0
        canNext: { const i = root.indexOfId(root.current ? root.current.id : ""); return i >= 0 && i < root.posts.length - 1; }
        favorite: root.isFavorite()
        albumOpen: root.albumOpen
        fullscreen: root.fullscreen
        reservedRight: root.reserved
        chromeIn: root.chromeIn
        motion: root.motion
        morphing: root.morphPhase !== "" || root.closing
        onBackClicked: root.requestClose()
        onPrevClicked: root.move(-1, false)
        onNextClicked: root.move(1, false)
        onAlbumClicked: root.toggleAlbum(false)
        onFavoriteClicked: root.toggleFavorite()
        onDownloadClicked: root.download()
        onExternalClicked: root.openExternal()
        onFullscreenClicked: root.toggleFullscreen()
        onPanelClicked: root.toggleDetails()
    }

    SidePanel {
        id: side
        post: root.current
        tagGroups: root.tagGroups
        fileSize: root.probedSize
        panelWidth: root.panelWidth
        reserved: root.reserved
        open: root.panelOpen
        opacity: root.morphPhase !== "" || root.closing ? 0 : 1
        Behavior on opacity { MorphNumber {} }
        onTagActivated: (tag, mode, anchor) => root.tagActivated(tag, mode, anchor)
        onOpenOriginalPost: root.openExternal()
        onWidthEdited: w => { root.resizing = true; root.setPanelWidth(w); resizeDone.restart(); }
    }
    Timer { id: resizeDone; interval: 200; onTriggered: root.resizing = false }

    VideoBar {
        id: videoBar
        property bool hovered: barHover.hovered
        visible: stage.videoPlayable && opacity > 0.01
        surface: stage.videoSurface
        shown: (root.controlsShown || !stage.videoSurface.playing) && root.morphPhase === "" && !root.closing
        width: Math.min(760, parent.width - root.reserved - 48)
        x: (parent.width - root.reserved - width) / 2
        y: parent.height - height - 20
        HoverHandler { id: barHover }
    }

    // Zoom readout.
    Rectangle {
        id: badge
        property bool shown: false
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.horizontalCenterOffset: -root.reserved / 2
        y: parent.height - 48
        width: badgeText.implicitWidth + 22
        height: 26
        radius: 8
        color: "#a014171b"
        opacity: shown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Text { id: badgeText; anchors.centerIn: parent; text: stage.zoom.percent + "%"; color: "#bbc5d4"; font.pixelSize: 11 }
        Timer { id: badgeTimer; interval: 900; onTriggered: badge.shown = false }
    }
    Connections {
        target: stage.zoom
        function onZoomChanged() {
            if (!stage.isVideo && stage.zoom.manual || badge.shown) {
                badge.shown = true;
                badgeTimer.restart();
            }
        }
    }
}
