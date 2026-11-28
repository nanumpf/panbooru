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
//       onTagActivated: (tag, mode) => ...   // mode: "replace" | "append" | "branch"
//       onRemoved: id => ...             // album/favorites removal succeeded (Cmd/Ctrl+Backspace)
//       onLeftSidebarToggleRequested: ...// B
//   }
//
// Files: viewer/ViewerStage (artwork, zoom/pan input), ViewerChrome (back, icon bar, edge buttons),
// SidePanel (DetailsPanel + TagPanel), VideoBar, VideoSurface, ViewerBackdrop.
// Keyboard: arrows/A/D navigate (even zoomed), F fullscreen, I details, B left sidebar, W favorite,
// S album (Shift+S full picker), Space/J/L video, Cmd/Ctrl+Backspace remove (album/favorites).
FocusScope {
    id: root

    property var posts: []
    property int index: 0
    property string source: "gelbooru"
    property string albumId: ""
    property string viewKey: ""
    /// The shell's left sidebar is revealed (hides the previous-image edge button).
    property bool leftSidebarOpen: false

    signal closeRequested()
    signal indexMoved(int index)
    signal loadMoreRequested()
    signal tagActivated(string tag, string mode)
    signal removed(string id)
    signal leftSidebarToggleRequested()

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

    Behavior on reserved { enabled: !root.resizing; NumberAnimation { duration: 380; easing.type: Easing.OutCubic } }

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
        current = p;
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
        panelOpen = ViewerSupport.panelOpen(viewKey);
        panelWidth = ViewerSupport.panelWidth(viewKey);
        showIndex(index);
        pushLayers();
        forceActiveFocus();
        revealControls();
    }
    onViewKeyChanged: {
        panelOpen = ViewerSupport.panelOpen(viewKey);
        panelWidth = ViewerSupport.panelWidth(viewKey);
    }
    Component.onDestruction: {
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
        if (!current || removing)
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
        Api.call("GET", "/api/library/favorites/lookup?remoteId=" + Api.encode(current.remoteId || id), undefined, function (r) {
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
            Api.call("DELETE", "/api/library/favorites/" + Api.encode(old), undefined, function (r) {
                if (!r.ok) { root.fallbackFavId = old; root.notify(r.message); }
            });
        } else {
            fallbackFavId = "pending";
            Api.call("POST", "/api/library/favorites", {
                remoteId: p.remoteId || p.id, tags: p.tags, width: p.width, height: p.height,
                mediaRef: p.mediaRef, rating: p.rating, score: p.score, postedAt: p.postedAt
            }, function (r) {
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
        const path = source === "album"
            ? "/api/library/albums/" + Api.encode(albumId) + "/items/" + Api.encode(id)
            : "/api/library/favorites/" + Api.encode(id);
        const at = indexOfId(id);
        const nextPost = postAt(at + 1) || postAt(at - 1);
        const nextId = nextPost ? nextPost.id : "";
        removing = true;
        Api.call("DELETE", path, undefined, function (r) {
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
                    root.current = null;
                    root.closeRequested();
                    return;
                }
                root.current = null;
                root.goTo(i);
            });
        });
    }

    // --- details panel --------------------------------------------------------------------------
    function toggleDetails() {
        panelOpen = !panelOpen;
        ViewerSupport.setPanelOpen(viewKey, panelOpen);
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
            Layers.push(root, function () { root.closeRequested(); });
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
                closeRequested();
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
        } else if (matches(event, "left-panel", Qt.Key_B)) {
            leftSidebarToggleRequested();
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

    // --- layers ----------------------------------------------------------------------------------------
    Rectangle { anchors.fill: parent; color: "black" }

    ViewerBackdrop {
        anchors.fill: parent
        source: stage.backdropUrl
    }

    ViewerStage {
        id: stage
        anchors.fill: parent
        post: root.current
        library: root.library
        reservedRight: root.reserved
        cursorHidden: !root.controlsShown && !chrome.pointerOverControls
        onFullscreenToggle: root.toggleFullscreen()
        onInteracted: root.revealControls()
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
        visible: root.showSpinner && stage.loading
        x: (parent.width - root.reserved) / 2 - 26
        y: parent.height / 2 - 26
        width: 52; height: 52; radius: 16
        color: "#b3101318"; border.width: 1; border.color: "#1affffff"
        Spinner { anchors.centerIn: parent; size: 22 }
    }
    IconButton {
        visible: stage.failed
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
        leftSidebarOpen: root.leftSidebarOpen
        onBackClicked: root.closeRequested()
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
        onTagActivated: (tag, mode) => root.tagActivated(tag, mode)
        onOpenOriginalPost: root.openExternal()
        onWidthEdited: w => { root.resizing = true; root.setPanelWidth(w); resizeDone.restart(); }
    }
    Timer { id: resizeDone; interval: 200; onTriggered: root.resizing = false }

    VideoBar {
        id: videoBar
        property bool hovered: barHover.hovered
        visible: stage.videoPlayable && opacity > 0.01
        surface: stage.videoSurface
        shown: root.controlsShown || !stage.videoSurface.playing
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
