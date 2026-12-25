import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Effects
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
//       moreComing: true                 // the list may still grow (loadMoreRequested)
//       onKeepLoadingRequested: ...      // the slideshow waits for more posts: also after a failure
//       revealed: {...}                  // blacklisted posts shown with Show on the page (id -> true)
//   }
//
// Tag blacklist (docs/features/tag-blacklist.md, "Viewer"): a post marked `blacklisted` and not
// in `revealed` is drawn blurred with a glass card (eye, "Blacklisted", the matching tag, Show,
// Next). Show reveals it until the viewer leaves the post. Next/previous step over blurred posts
// (ViewerLogic.stepUnblurred); the viewer only stops on one when it was opened on it.
//
// Files: viewer/ViewerStage (artwork, zoom/pan input), ViewerChrome (back, icon bar, edge buttons),
// SidePanel (DetailsPanel + TagPanel), VideoBar, VideoSurface, ViewerBackdrop, ViewerSlideshow
// (with SlideshowBar; startSlideshow() starts it, also right after creation).
// Keyboard: arrows/A/D navigate (even zoomed), F fullscreen, I details, W favorite,
// S album: toggles the post in the view's quick add album when there is one, else the picker
// (Shift+S: always the picker), Space/J/L video, P slideshow (Space pauses it), Cmd/Ctrl+Backspace
// remove (album/favorites).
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
    property var revealed: ({})
    property bool moreComing: false

    signal closeRequested()
    signal indexMoved(int index)
    signal loadMoreRequested()
    signal keepLoadingRequested()
    signal tagActivated(string tag, string mode, var anchor)
    signal removed(string id)

    readonly property bool library: source !== "gelbooru"
    readonly property bool fullscreen: Window.window !== null && Window.window.visibility === Window.FullScreen
    readonly property alias stage: stage
    readonly property alias slideshow: slideshow
    readonly property alias videoBarHeight: videoBar.height
    property var current: null
    /// What the stage draws: `current`, but when the open post gained a better copy, the copy it was
    /// opened with. The file is the same, so image, zoom and playback go on untouched.
    readonly property var stagePost: current && _drawnPost && _drawnPost.id === current.id ? _drawnPost : current
    property var _drawnPost: null
    /// Notes of `current` ([] while loading, for video and for blurred posts).
    property var notes: []
    property string _notesFor: ""
    /// Notes drawn over the image; remembered across posts and restarts.
    property bool notesShown: Prefs.get("viewer/notes", true) !== false
                              && Prefs.get("viewer/notes", true) !== "false"
    property int direction: 1
    property bool controlsShown: true
    property bool panelOpen: false
    property real panelWidth: 310
    property bool resizing: false
    /// Width the details panel takes from the stage; on a phone it is a sheet over it instead.
    property real reserved: panelOpen && !Shell.compact ? panelWidth : 0
    readonly property bool detailsAsSheet: panelOpen && Shell.compact
    onDetailsAsSheetChanged: detailsAsSheet ? detailsSheet.open() : detailsSheet.close()
    property var tagGroups: []
    property real probedSize: -1
    property bool albumOpen: false
    property int favTick: 0
    property bool removing: false
    property int _prevVisibility: Window.Windowed
    /// The post shown with the card's Show (until the viewer leaves it).
    property string shownId: ""
    readonly property bool blurred: current !== null && shownId !== current.id
                                    && ViewerLogic.isBlurred(current, revealed)
    /// Where a step back and forward lands ({previous, next}, -1 for none), worked out once per
    /// change of the post, the list or the reveals. Bindings and swipes read this instead of asking
    /// ViewerLogic each time: a call with the whole `posts` list costs milliseconds on a long one.
    readonly property var neighborIndices: current
        ? ViewerLogic.neighbors(posts, current.id, revealed) : ({ previous: -1, next: -1 })
    function stepTarget(delta) {
        if (!current)
            return -1;
        if (delta === 1 || delta === -1)
            return delta > 0 ? neighborIndices.next : neighborIndices.previous;
        return ViewerLogic.stepUnblurred(posts, current.id, delta, revealed);
    }

    Behavior on reserved { enabled: !root.resizing; NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

    focus: true
    clip: true

    // --- current post ------------------------------------------------------------------------
    function postAt(i) { return i >= 0 && i < posts.length ? posts[i] : null; }
    function indexOfId(id) { return ViewerLogic.indexOfId(posts, id); }
    // `noHold`: a swipe landed, and its preview stands in for the held still.
    function showIndex(i, noHold) {
        const p = postAt(i);
        if (!p || (current && current.id === p.id))
            return;
        if (stage.videoPlayable)
            stage.videoSurface.remember();
        if (!noHold)
            stage.hold();
        shownId = "";
        current = p;
        _drawnPost = null;
        // Hosts may hand over `posts` and `gallery` right after creation (Loader.onLoaded), so the
        // open morph is decided once the first post is known and the current call stack is done.
        if (_enterPending) {
            _enterPending = false;
            Qt.callLater(beginEnter);
        }
        probedSize = -1;
        onCurrentShown();
    }
    // Hosts hand over `posts` and `index` one after the other once the viewer exists (ExplorePage
    // in Loader.onLoaded, with an index that still names the post viewed before until the
    // workspace catches up). The first post is shown once that is done: showing the ones on the
    // way would load their media, and start a video that is not the one opened.
    property bool _startPending: true
    function _start() {
        if (!_alive)
            return;
        _startPending = false;
        showIndex(index);
    }
    onIndexChanged: if (!_startPending && !_pickerHolds) showIndex(index)
    /// The album picker is open over a library post: the viewer stays on that post, also when the
    /// picker takes it out of the list, so that every click in it acts on the post on screen.
    readonly property bool _pickerHolds: albumOpen && library
    onPostsChanged: {
        if (!current) {
            if (!_startPending)
                showIndex(index);
            return;
        }
        const i = indexOfId(current.id);
        if (i < 0) {
            cancelSwipe();
            // Later: the host may be about to hand over the index that goes with the new list.
            Qt.callLater(_leaveGonePost);
        } else {
            _takeCopies(posts[i]);
        }
        if (i >= 0 && i !== index && !removing)
            Qt.callLater(_followMovedPost); // later, as above
    }
    /// The open post is at another place of the list. In a collection it moved there: the host's
    /// index follows it. Explore's index names the post stored for its view, so if that is still
    /// another one, the list is another view's that has the open post too: that view's post is shown.
    function _followMovedPost() {
        if (!_alive || !current || removing)
            return;
        const i = indexOfId(current.id);
        if (i < 0 || i === index)
            return;
        if (library)
            indexMoved(i);
        else
            showIndex(index);
    }
    /// The open post left the list other than through removeCurrent (its heart, the album picker, or
    /// another Explore view's list came in): on to the post in its place, as after a removal: past
    /// blurred posts. A collection without another post to show closes the viewer; Explore's list
    /// is also empty while its view loads.
    /// With the picker open it waits until that closes.
    function _leaveGonePost() {
        if (!_alive || !current || removing || closing || _pickerHolds || indexOfId(current.id) >= 0)
            return;
        const clear = p => !p.blacklisted || revealed[p.id] === true;
        // No index: the view's open post is not in its list (safe mode hides it). It stays stored.
        let i = index < 0 ? -1 : posts.findIndex((p, at) => at >= index && clear(p));
        for (let at = Math.min(index, posts.length) - 1; i < 0 && at >= 0; --at)
            if (clear(posts[at]))
                i = at;
        if (i >= 0)
            goTo(i);
        else if (library)
            requestClose();
    }
    /// The open post gained a copy in place (a Multi-Booru feed): details, tags, notes and every
    /// action use the post as it is now.
    function _takeCopies(post) {
        if (ViewerSupport.actId(post) === ViewerSupport.actId(current)
                && (post.copies || []).length === (current.copies || []).length)
            return;
        // Media that could not be loaded is tried from the better copy.
        _drawnPost = stage.failed ? null : stagePost;
        current = post;
        refreshTags();
        probeFileSize();
    }
    Component.onCompleted: {
        // The details panel always starts closed; only its width is remembered.
        panelOpen = false;
        panelWidth = ViewerSupport.panelWidth(viewKey);
        Qt.callLater(_start);
        pushLayers();
        forceActiveFocus();
        revealControls();
    }
    onViewKeyChanged: {
        panelWidth = ViewerSupport.panelWidth(viewKey);
    }
    onCoversGalleryChanged: Shell.viewerCovers = coversGallery
    Component.onDestruction: {
        if (coversGallery)
            Shell.viewerCovers = false;
        _alive = false;
        setTileHidden(null);
        if (stage.videoPlayable)
            stage.videoSurface.remember();
        if (fullscreen && _weEnteredFullscreen)
            setFullscreen(false);
        removeLayers();
    }

    function onCurrentShown() {
        closePicker(); // it is for the post before
        refreshTags();
        probeFileSize();
        prefetch();
        if (ViewerLogic.wantsMore(index, posts.length))
            loadMoreRequested();
    }

    // Stepping to another post hides the controls, whether by key or by an edge arrow (those
    // stay up on their own while hovered); the next pointer movement brings them back.
    // `fromSwipe`: called when a swipe's slide lands; any other move first settles a swipe.
    function move(delta, fromSwipe) {
        if (!fromSwipe)
            settleSwipe();
        if (!current || removing || morphPhase !== "" || closing)
            return;
        const target = stepTarget(delta);
        if (target < 0)
            return;
        direction = delta > 0 ? 1 : -1;
        stage.direction = direction;
        goTo(target, fromSwipe === true);
        if (!(fromSwipe && Shell.compact))
            hideControls();
    }
    function goTo(i, noHold) {
        showIndex(i, noHold);
        indexMoved(i);
        // A host that does not update `index` must not leave the viewer stuck.
        if (root.index !== i)
            root.index = i;
    }

    // --- trackpad swipe / mouse wheel ---------------------------------------------------------
    // At the initial zoom (and on videos and blurred posts) the stage hands plain wheel events
    // here. A trackpad swipe drags the stage with the fingers; on lift-off it slides on to the
    // neighbor or springs back, on a spring that starts at the fingers' speed (SpringValue,
    // docs/superpowers/specs/2026-12-14-gesture-physics-design.md). A mouse wheel steps one post
    // per notch, like the arrow keys.
    property real slideX: 0
    /// -1 / +1 while the slide to that neighbor runs, 0 otherwise.
    property int swipeStep: 0
    readonly property bool swipeAnimating: swipeSlide.running
    readonly property real swipeSpan: Math.max(1, stage.width - reserved) + 24
    /// The way between a post's place and the window's right edge (plus the gap). With the info
    /// panel open it is longer than `swipeSpan`, as it leads on under the panel.
    readonly property real swipeTravel: stage.width + 24
    /// Where a post is drawn that the swipe has at `x` (0: its place). Right of its place it moves
    /// faster, so that it covers `swipeTravel` while the other post covers `swipeSpan`: it enters
    /// and leaves at the window's edge, not in the middle of the see-through panel.
    function swipePlace(x) { return x > 0 ? x * swipeTravel / swipeSpan : x; }
    /// Where the current post is drawn.
    readonly property real shownX: swipePlace(slideX)
    /// Backdrop parallax: inside its column (which moves with the post) the blurred picture lags
    /// behind by this share of the slide, so it reads as a farther layer.
    readonly property real backdropParallax: 0.4
    /// How far the backdrop picture may shift: the widest swipe span (no info panel), so toggling
    /// the panel does not resize, and so move, the blurred picture.
    readonly property real backdropOverscan: swipeTravel * backdropParallax
    /// Rubber-banding past the first or last post: no neighbor slides in, and the background stays
    /// put (only the post moves), so no void opens beside it.
    readonly property bool swipeAtEnd: slideX !== 0
        && (slideX > 0 ? neighborIndices.previous : neighborIndices.next) < 0
    /// The neighbors have their previews in place. Both: a quick second swipe starts while the
    /// post the first one left is still on screen on the other side.
    readonly property bool swipeMoving: swipe.dragging || swipeAnimating
    /// Where the post stood when the drag began (a caught slide): the drag moves it from there.
    property real swipeBase: 0
    /// The post a landed swipe moved to: its preview stays on top (and moves with the stage)
    /// until the stage shows it (checked after the stage's bindings have caught up), at most
    /// `swipeHeldTimer` long.
    property var swipeHeld: null
    /// The post a landing swipe is leaving, while the viewer switches: keeps its decoded still
    /// alive until the preview beside the new post has it.
    property var swipeLeft: null
    readonly property bool _swipeLanded: swipeHeld !== null && stage.post !== null
                                         && stage.post.id === swipeHeld.id && !stage.loading
    on_SwipeLandedChanged: if (_swipeLanded) Qt.callLater(_releaseSwipeHeld)
    function _releaseSwipeHeld() {
        if (_swipeLanded)
            swipeHeld = null;
    }
    onSwipeHeldChanged: if (swipeHeld) swipeHeldTimer.restart(); else swipeHeldTimer.stop()
    Timer {
        id: swipeHeldTimer
        interval: 2000
        onTriggered: root.swipeHeld = null
    }

    SwipeTracker {
        id: swipe
        // The distance to the neighbor's landing spot (a post width plus the gap).
        width: root.swipeSpan
        // Trackpad travel is a fraction of the screen: the post moves 2x the fingers. A finger on
        // the screen holds the post itself.
        gain: root.touchSwiping ? 1 : 2
        // From a caught post both ways are open here: `dragShown` gives way where no post is.
        canPrevious: root.neighborIndices.previous >= 0 || root.swipeBase !== 0
        canNext: root.neighborIndices.next >= 0 || root.swipeBase !== 0
        busy: root.removing || root.morphPhase !== "" || root.closing
        onOffsetChanged: if (dragging) root.slideX = root.dragShown(offset)
        // A new drag (not fingers merely landing: only a swipe that has begun) catches a slide
        // still running and holds the post where it stands; quick successive swipes all count.
        // A slide to a neighbor switches to that post right there, and the fingers move it on.
        onDraggingChanged: {
            if (!dragging) {
                // A drag that ended without a release (dropped by the tracker) leaves nothing
                // behind; after a release the slide is running or has already landed.
                if (root.swipeStep === 0 && !swipeSlide.running) {
                    root.swipeBase = 0;
                    root.slideX = 0;
                }
                return;
            }
            swipeSlide.stop();
            // Where it stands, measured from the post it is heading for: set before the switch,
            // whose change of neighbors already moves the post by the drag.
            root.swipeBase = root.slideX + root.swipeStep * root.swipeSpan;
            if (root.swipeStep !== 0)
                root.landSwipe();
        }
        onReleased: (step, velocity) => root.swipeReleased(step, velocity)
    }
    // macOS: the swipe follows real finger travel (scroll deltas are accelerated). Only while the
    // viewer is open; elsewhere it never reports and the scroll deltas drive the swipe.
    TrackpadFingers {
        window: root.Window.window
        onMoved: (dxMm, timeMs) => swipe.fingerTravel(dxMm, timeMs)
    }
    SpringValue {
        id: swipeSlide
        enabled: !root.reducedMotion
        onValueChanged: {
            if (!running)
                return;
            root.slideX = value;
            // All but there: switch to the post now and let the last few pixels play out.
            if (root.swipeStep !== 0 && value !== target && Math.abs(target - value) < 4)
                root.landSwipe();
        }
        onSettled: {
            root.slideX = value;
            if (root.swipeStep !== 0)
                root.finishSwipe();
        }
    }
    /// Where the post stands during a drag `offset` from where it was caught. Past its own place
    /// toward a side with no post it gives way, and it never goes beyond the post it left.
    function dragShown(offset) {
        const x = swipeBase + offset;
        if (swipeBase === 0)
            return x;
        const open = x > 0 ? neighborIndices.previous >= 0 : neighborIndices.next >= 0;
        return Math.max(-swipeSpan, Math.min(swipeSpan, open ? x : x * 0.3));
    }
    // Phone layout: a finger on the stage drives the same swipe as the trackpad; a steep way down
    // closes the viewer on lift-off.
    property bool touchSwiping: false
    property point touchWay
    function handleTouchDrag(phase, dx, dy) {
        if (phase === Qt.ScrollBegin) {
            touchSwiping = true;
            touchWay = Qt.point(0, 0);
        }
        touchWay = Qt.point(touchWay.x + dx, touchWay.y + dy);
        const sideways = swipe.dragging;
        swipe.feed(phase, dx, dy, true, Date.now());
        if (phase !== Qt.ScrollEnd)
            return;
        touchSwiping = false;
        if (!sideways && ViewerLogic.swipeCloses(touchWay.x, touchWay.y))
            requestClose();
    }
    function cancelTouchDrag() {
        touchSwiping = false;
        cancelSwipe();
    }
    function handleWheel(event) {
        if (event.phase === Qt.NoScrollPhase) {
            const n = swipe.wheelSteps(event.angleDelta.x, event.angleDelta.y, event.inverted);
            if (swipe.dragging)
                return;
            for (let k = 0; k < Math.abs(n); ++k)
                move(n > 0 ? 1 : -1);
            return;
        }
        swipe.feed(event.phase, event.pixelDelta.x, event.pixelDelta.y, event.inverted, Date.now());
    }
    /// `velocity`: the post's speed at lift-off in px per ms (+ = moving right).
    function swipeReleased(step, velocity) {
        const speed = (velocity || 0) * 1000;
        const caught = swipeBase !== 0;
        swipeSlide.stop();
        swipeBase = 0;
        // A caught post let go without a swipe of its own: on to whichever post is nearer.
        if (step === 0 && caught && Math.abs(slideX) > swipeSpan / 2)
            step = slideX < 0 ? 1 : -1;
        // The posts may have changed during the drag: ask again.
        const go = step !== 0 && stepTarget(step) >= 0;
        swipeStep = go ? step : 0;
        if (!swipeSlide.enabled) {
            // Reduced motion: no slide.
            if (go)
                finishSwipe();
            else
                slideX = 0;
            return;
        }
        const to = go ? -step * swipeSpan : 0;
        const way = Math.sign(to - slideX);
        // px per second toward where it is going (negative: the fingers were moving away).
        let toward = way * speed;
        swipeSlide.tuning = go ? SpringValue.Snappy : SpringValue.Rebound;
        // The fingers set the pace: a flick lands in about 250 ms, a slow push glides in.
        swipeSlide.response = go ? swipeSlide.landingResponse(toward) : 0;
        const limit = swipeSlide.noOvershootSpeed(to - slideX);
        if (go) {
            // Never past its landing spot, and a release moving the other way starts from rest.
            toward = Math.max(0, Math.min(toward, limit));
        } else {
            // Flicked back, it may swing past rest, but not so far that the other neighbor shows.
            toward = Math.max(-4000, Math.min(toward, 4000, limit / 2));
        }
        swipeSlide.jump(slideX);
        swipeSlide.target = to;
        swipeSlide.start(way * toward);
    }
    /// Switches to the neighbor the slide is heading for without touching the motion: the slide
    /// (or the caught post) goes on, now measured from that post.
    function landSwipe() {
        const s = swipeStep;
        const post = postAt(stepTarget(s));
        if (!post) {
            finishSwipe();
            return;
        }
        swipeHeld = post;
        swipeLeft = current;
        swipeStep = 0;
        if (swipeSlide.running)
            swipeSlide.shift(-swipeSlide.target);
        else
            slideX += s * swipeSpan;
        move(s, true);
        swipeLeft = null;
    }
    /// Ends the slide at once, on its neighbor if it was heading for one.
    function finishSwipe() {
        const s = swipeStep;
        swipeHeld = s !== 0 ? postAt(stepTarget(s)) : null;
        swipeStep = 0;
        swipeSlide.stop();
        swipeBase = 0;
        slideX = 0;
        if (s !== 0)
            move(s, true);
    }
    function cancelSwipe() {
        swipe.cancel();
        swipeStep = 0;
        swipeSlide.stop();
        swipeBase = 0;
        slideX = 0;
        swipeHeld = null;
    }
    // Another navigation lands a sliding swipe first, and drops a drag or a spring-back.
    function settleSwipe() {
        if (swipeStep !== 0)
            finishSwipe();
        else if (swipe.dragging || swipeAnimating || slideX !== 0)
            cancelSwipe();
        swipeHeld = null;
    }

    // --- prefetch / tags ----------------------------------------------------------------------
    function prefetch() {
        if (!current)
            return;
        const here = posts.findIndex(p => p && p.id === current.id);
        // The plan only reaches `preloadCount` posts either way: hand it that window, not the
        // whole list (copying every post and its tags into C++ costs milliseconds on a long one).
        const reach = MediaLogic.preloadCount() + 1;
        const nearby = here < 0 ? posts : posts.slice(Math.max(0, here - reach), here + reach + 1);
        const plan = MediaLogic.neighborWarmPlan(nearby, current.id, direction, library);
        const dpr = root.Window.window ? root.Window.window.devicePixelRatio : Screen.devicePixelRatio;
        for (const entry of plan) {
            const at = posts.findIndex(p => p && p.id === entry.postId);
            ViewerSupport.ensureTags(entry.tags, at < 0 ? entry.postId : tagKey(posts[at]),
                                     entry.postId !== current.id);
            if (at < 0)
                continue;
            const post = posts[at];
            // Decoded images are large (an original up to 8192 px a side): only the current post
            // and its nearest neighbors are decoded ahead; the rest are only downloaded.
            const near = Math.abs(at - here) <= 2;
            ViewerSupport.warm(entry.requests, stage.stillPath(post), post.width || 0,
                               post.height || 0, near, dpr);
            // Their notes too, so stepping there shows the boxes at once (the backend keeps them;
            // a post known to have none costs nothing).
            if (near && post.id !== current.id && post.kind !== "video" && post.hasNotes !== false)
                ViewerSupport.notes(post, function () {});
        }
    }
    /** The post key whose booru knows the post's tags: a library post's `remoteId`, else the acted copy's. */
    function tagKey(post) { return post ? post.remoteId || ViewerSupport.actId(post) : ""; }
    function refreshTags() {
        if (!current) {
            tagGroups = [];
            return;
        }
        ViewerSupport.ensureTags(current.tags, tagKey(current));
        tagGroups = MediaLogic.groupTags(current.tags, ViewerSupport.tagMeta(current.tags, tagKey(current)));
    }
    Connections {
        target: ViewerSupport
        function onTagsChanged() { root.refreshTags(); }
    }
    function probeFileSize() {
        if (!current || !panelOpen || typeof current.fileSize === "number")
            return;
        const id = current.id;
        // The file the stage loaded.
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
    Connections {
        target: Favorites
        function onChanged() { root.favTick++; }
    }
    function isFavorite() {
        favTick;
        return current !== null && Favorites.isFavorite(current);
    }
    function toggleFavorite() {
        if (current)
            Favorites.toggle(current, function () {});
    }
    function notify(message) {
        Toasts.show(message || qsTr("Something went wrong."), { tone: "info" });
    }
    // The view's quick add album (the picker arms it): S and the album button toggle the post in
    // it without opening the picker; Shift+S always opens the picker.
    readonly property var quickTarget: viewKey !== "" ? QuickAlbum.target(viewKey) : ({})
    readonly property string quickTargetId: quickTarget.id || ""
    // Membership in it is known for Explore posts (ExplorePage looks it up for its results).
    readonly property bool inQuickTarget: !library && quickTargetId !== "" && current !== null
                                          && QuickAlbum.inAlbum(quickTargetId, ViewerSupport.actId(current))

    function _dragCurrent() {
        // The picker takes drag posts, as the gallery passes them: an Explore post carries its
        // Gelbooru id as `id`, which the membership lookup cannot use as it is.
        const itemId = library ? (current.remoteId ? "" : current.id) : Favorites.itemId(current);
        return QuickAlbum.dragPost(current, itemId);
    }
    function toggleAlbum(full) {
        if (!current)
            return;
        const picker = _picker();
        if (picker && picker.opened) {
            closePicker();
            return;
        }
        if (!full && quickTargetId !== "") {
            const post = current;
            QuickAlbum.toggle(viewKey, _dragCurrent(), function (result) {
                if (result === "gone" || result === "failed") {
                    if (result === "failed")
                        root.notify(qsTr("Album could not be updated"));
                    if (root.current && root.current.id === post.id)
                        root.openPicker();
                    return;
                }
                Library.refreshAlbums();
            });
            return;
        }
        openPicker();
    }
    function openPicker() {
        const picker = _picker();
        if (!picker || !current)
            return;
        picker.openFor(chrome.albumButton, [_dragCurrent()], { viewId: viewKey });
        albumOpen = true;
    }
    function closePicker() {
        if (_pickerObj && _pickerObj.visible)
            _pickerObj.close();
        albumOpen = false;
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
                    _pickerObj.closed.connect(function () {
                        root.albumOpen = false;
                        root._leaveGonePost();
                    });
            }
        }
        return _pickerObj;
    }
    function download() {
        if (!current)
            return;
        const name = ViewerLogic.downloadName(current);
        Api.download(MediaLogic.mediaBaseFor(current, library) + "?download=1", name, function (r) {
            if (!r.ok)
                root.notify(r.message || qsTr("Download failed."));
        });
    }
    // `edit`: the fragment asks the Panbooru userscript (src/app/userscripts) to open the post's
    // tag editor. The browser keeps the fragment; Gelbooru never receives it.
    function openExternal(edit) {
        if (current)
            Qt.openUrlExternally(ViewerLogic.externalUrl(current) + (edit ? "#panbooru-edit" : ""));
    }

    /// The page of another copy of the post (`id`: its key, from `copies`).
    function openCopy(id) {
        Qt.openUrlExternally(ViewerLogic.externalUrl({ id: id }));
    }

    function copyLink() {
        if (current && ViewerLogic.copyLink(current))
            notify(qsTr("Link copied"));
    }

    function copyMd5() {
        if (current && ViewerLogic.copyMd5(current))
            notify(qsTr("MD5 copied"));
    }

    // --- removal (album / favorites), section 26 ----------------------------------------------
    function removeCurrent() {
        if (!library || !current || removing)
            return;
        cancelSwipe();
        const id = current.id;
        const after = ViewerLogic.afterRemoval(posts, id, revealed);
        const nextId = after.nextId;
        removing = true;
        const done = function (r) {
            if (!root || !root._alive)
                return; // closed meanwhile
            if (!r.ok) {
                root.removing = false;
                root.notify(r.message);
                return;
            }
            departure.start(stage);
            root.direction = after.direction;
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
    function loadNotes() {
        const p = current;
        if (!p || blurred || p.kind === "video") {
            notes = [];
            _notesFor = "";
            return;
        }
        const key = ViewerSupport.actId(p);
        if (_notesFor === key)
            return;
        notes = [];
        _notesFor = key;
        ViewerSupport.notes(p, function (list) {
            if (root._notesFor === key && root.current && ViewerSupport.actId(root.current) === key)
                root.notes = list || [];
        });
    }
    onCurrentChanged: loadNotes()
    onBlurredChanged: loadNotes()
    function toggleNotes() {
        if (notes.length === 0)
            return false;
        notesShown = !notesShown;
        Prefs.set("viewer/notes", notesShown);
        return true;
    }
    /// The ⋮ menu of the phone layout: what the icon bar has no room for or only a key does.
    function moreItems() {
        return [
            { id: "picker", label: qsTr("Choose album…"), icon: "book-image", when: quickTargetId !== "" },
            { id: "external", label: qsTr("Open booru page"), icon: "external" },
            { id: "edit", label: qsTr("Edit on booru"), icon: "pencil" },
            { id: "link", label: qsTr("Copy booru link"), icon: "link" },
            { id: "md5", label: qsTr("Copy MD5"), icon: "hash", when: Prefs.developerMode && !!current && !!current.md5 },
            { id: "notes", label: qsTr("Notes"), icon: "notes", checked: notesShown, when: notes.length > 0 },
            { id: "slideshow", label: qsTr("Slideshow"), icon: "play", checked: slideshow.active },
            { id: "fullscreen", label: qsTr("Fullscreen"), icon: "full", checked: fullscreen },
            { id: "remove", label: source === "album" ? qsTr("Remove from album") : qsTr("Remove from favorites"),
              icon: "trash", danger: true, separator: true, when: library }
        ].filter(it => it.when !== false);
    }
    function moreAction(id) {
        switch (id) {
        case "picker": toggleAlbum(true); break;
        case "external": openExternal(false); break;
        case "edit": openExternal(true); break;
        case "link": copyLink(); break;
        case "md5": copyMd5(); break;
        case "notes": toggleNotes(); break;
        case "slideshow": toggleSlideshow(); break;
        case "fullscreen": toggleFullscreen(); break;
        case "remove": removeCurrent(); break;
        }
    }
    function startSlideshow() { slideshow.start(); }
    function toggleSlideshow() {
        if (slideshow.active)
            slideshow.stop();
        else
            slideshow.start();
    }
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

    QtObject { id: fsOwner }
    onFullscreenChanged: {
        if (fullscreen)
            Layers.push(fsOwner, function () { root.setFullscreen(false); });
        else
            Layers.remove(fsOwner);
    }
    function pushLayers() {
        Layers.push(root, function () { root.requestClose(); });
    }
    function removeLayers() {
        Layers.remove(root);
        Layers.remove(fsOwner);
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
    /// Phone layout: a tap on the picture. Shown this way they stay, except over a playing video.
    function toggleControls() {
        if (controlsShown) {
            hideControls();
            return;
        }
        revealControls();
        if (!videoRuns && !slideshow.controller.running)
            hideTimer.stop();
    }
    readonly property bool videoRuns: stage.videoPlayable && stage.videoSurface.playing
    onVideoRunsChanged: if (Shell.compact && videoRuns && controlsShown) hideTimer.restart()
    Timer {
        id: hideTimer
        interval: 2200
        onTriggered: {
            // A finger leaves the pointer where it last touched, so resting there says nothing.
            const over = !Shell.compact && (chrome.pointerOverControls || videoBar.hovered || slideshow.barHovered);
            if (root.albumOpen || over || Shell.compact && videoBar.scrubbing)
                hideTimer.restart();
            else
                root.controlsShown = false;
        }
    }
    // Only real pointer movement reveals: the hover updates Qt sends when the content under a
    // still pointer changes (a new post, a click on an edge arrow) must not undo a hide.
    // A finger on a phone toggles them with a tap instead.
    HoverHandler {
        property point last: Qt.point(-1, -1)
        onPointChanged: {
            const p = point.scenePosition;
            if (p.x === last.x && p.y === last.y)
                return;
            last = p;
            // Controls that a tap left up stay so: a touch on one of their buttons, which the
            // stage does not see, gives a pointer position too.
            const staying = root.controlsShown && !hideTimer.running;
            if (!Shell.compact || !staying && !stage.touchExplains(p))
                root.revealControls();
        }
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
    // Configurable actions match through Shortcuts; the others (and unbound ones) by their
    // fixed plain key.
    function matches(event, id, plainKey) {
        if (Shortcuts.matches(event, id))
            return true;
        return plainKey !== undefined && event.key === plainKey
            && !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier | Qt.ShiftModifier));
    }
    Keys.onPressed: event => {
        if (focusedText())
            return;
        const k = event.key;
        const mods = event.modifiers;
        let handled = true;
        let navigated = false;
        if (k === Qt.Key_Escape) {
            handled = false; // Escape arrives through Layers.closeTop()
        } else if (matches(event, "remove")) {
            removeCurrent();
        } else if (!focusedSlider() && matches(event, "previous", Qt.Key_Left)) {
            move(-1);
            navigated = true;
        } else if (!focusedSlider() && matches(event, "next", Qt.Key_Right)) {
            move(1);
            navigated = true;
        } else if (event.isAutoRepeat) {
            handled = false;
        } else if (matches(event, "favorite", Qt.Key_W)) {
            toggleFavorite();
        } else if (matches(event, "album", Qt.Key_S)) {
            toggleAlbum(false);
        } else if (k === Qt.Key_S && (mods & Qt.ShiftModifier) && !(mods & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))) {
            toggleAlbum(true);
        } else if (matches(event, "download")) {
            download();
        } else if (matches(event, "open-source")) {
            openExternal(false);
        } else if (matches(event, "open-source-edit")) {
            openExternal(true);
        } else if (matches(event, "copy-link")) {
            copyLink();
        } else if (matches(event, "fullscreen", Qt.Key_F)) {
            toggleFullscreen();
        } else if (matches(event, "details", Qt.Key_I)) {
            toggleDetails();
        } else if (matches(event, "notes", Qt.Key_N)) {
            handled = toggleNotes();
        } else if (stage.videoPlayable && matches(event, "seek-back", Qt.Key_J)) {
            stage.videoSurface.seekBy(-10);
        } else if (stage.videoPlayable && matches(event, "seek-forward", Qt.Key_L)) {
            stage.videoSurface.seekBy(10);
        } else if (slideshow.active && matches(event, "play", Qt.Key_Space)) {
            slideshow.toggle();
        } else if (stage.videoPlayable && matches(event, "play", Qt.Key_Space)) {
            // Not behind the blur: Show comes first.
            if (!blurred)
                stage.videoSurface.togglePlayback();
        } else if (matches(event, "slideshow")) {
            toggleSlideshow();
        } else {
            handled = false;
        }
        event.accepted = handled;
        if (handled && !navigated)
            revealControls();
    }
    // Space on a focused button must activate the button, not toggle playback: buttons take
    // TabFocus only, so mouse clicks leave the viewer focused.

    // --- open / close morph ------------------------------------------------------------------------
    // Shared-element flight between the gallery tile and the fitted artwork (web viewer-morph.ts):
    // a squircle-clipped, cover-cropped copy of the image flies from the tile box to the displayed
    // image box on a spring (SpringValue, the Flight tuning: it lands about 400 ms from rest) while the black
    // veil, the blurred backdrop and the top chrome fade in and the sidebar slides out. On landing
    // the stage shows beneath the layer, which fades out over 200 ms. Close plays it backwards onto
    // the (live) tile. The flight can turn around from where it is: closing during the open flies
    // back to the tile, and a click on the flying image during the close opens the post again.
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
            morphAnim.jump(0);
            morphAnim.target = 1;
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
        // Still flying in (or about to): the flight turns around instead of starting over.
        const turning = morphPhase === "enter" && (morphAnim.running || enterStart.running);
        enterStart.stop();
        if (!turning)
            morphAnim.stop();
        handoff.stop();
        morphLayer.opacity = 1;
        closePicker();
        cancelSwipe();
        closing = true;
        chromeIn = false;
        hideControls();
        if (reducedMotion) {
            setTileHidden(null);
            closeRequested();
            return;
        }
        if (turning) {
            // The layer already flies between the tile (0) and the image (1): send it back to
            // the tile from where it is, at the speed it has.
            veil = 0;
            backdropIn = false;
            morphPhase = "leave";
            if (morphAnim.running) {
                morphAnim.target = 0;
            } else {
                morphAnim.jump(0);
                morphAnim.start(0);
            }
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
        morphAnim.jump(1);
        morphAnim.target = 0;
    }
    /// A click on the image flying back to its tile: the close turns around and the post opens
    /// again, from where the image is.
    function reopen() {
        if (!closing || morphPhase !== "leave" || !morphAnim.running)
            return;
        closing = false;
        // Escape and Back reach the viewer again (closing took it off the layer stack).
        pushLayers();
        // The close may have left fullscreen: land where the image is now.
        const to = displayRect();
        if (to)
            _morphTo = to;
        chromeIn = true;
        veil = 1;
        backdropIn = true;
        morphPhase = "enter";
        morphAnim.target = 1;
    }
    Timer {
        id: closeFade
        interval: Theme.viewerMorphMs
        onTriggered: root.closeRequested()
    }

    SpringValue {
        id: morphAnim
        tuning: SpringValue.Flight
        epsilon: 0.002
        enabled: !root.reducedMotion
        onValueChanged: if (running) root.morphT = value
        onSettled: {
            root.morphT = value;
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

    // Swallow presses and wheel the viewer's own layers leave unaccepted. This alone does not stop
    // a press on a pointer handler that only takes a passive grab (TapHandler's DragThreshold,
    // DragHandler): Qt then hands the press to pointer handlers underneath (the sidebar's New
    // search, gallery tiles) and never to this MouseArea. So while the viewer covers the window,
    // AppShell turns the sidebar and the page off; during the open and close flights, when they
    // show through and must not dim, the stage and the notes are off instead and the flying
    // image's tap grabs the press.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    // The neighbors' stills, each drawn as one barely visible pixel under the veil, so their
    // textures are already on the GPU when a swipe brings them in (uploading a large original on
    // the swipe's first frame drops that frame). Same URL and size as SwipePreview's still, so
    // they share the decoded image and its texture.
    component NeighborWarm: Image {
        property var post: null
        readonly property string path: post ? stage.stillPath(post) : ""
        width: 1
        height: 1
        opacity: 0.01
        source: path ? Api.image(path) : ""
        asynchronous: true
        cache: true
        sourceSize: post ? Qt.size(Math.min(Math.max(post.width, 1), 4096),
                                   Math.min(Math.max(post.height, 1), 4096))
                         : Qt.size(0, 0)
    }
    NeighborWarm { post: root.postAt(root.neighborIndices.previous) }
    NeighborWarm { post: root.postAt(root.neighborIndices.next) }
    NeighborWarm { post: root.swipeLeft }
    // The neighbors' backdrop thumbs, decoded ahead the same way (same URL and sourceSize as
    // ViewerBackdrop's layers), so a step finds them in the cache and the backdrop swaps on the
    // same frame as the artwork instead of a few frames later.
    component BackdropWarm: Image {
        property var post: null
        width: 1
        height: 1
        opacity: 0.01
        source: post && MediaLogic.mediaBaseFor(post, root.library)
                ? Api.image(MediaLogic.thumbPath(post, root.library)) : ""
        asynchronous: true
        fillMode: Image.PreserveAspectCrop
        cache: true
        sourceSize: Qt.size(160, 160)
    }
    BackdropWarm { post: root.postAt(root.neighborIndices.previous) }
    BackdropWarm { post: root.postAt(root.neighborIndices.next) }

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
        // After a landed swipe the neighbor's backdrop already shows the new post's: swap under
        // it at once, so no crossfade is still running when it goes.
        quickLoadMs: root.swipeHeld ? 1000000 : 120
        // Slides with the post during a trackpad swipe; clipped so its blur overscan does not
        // spill (undimmed) over the neighbor's backdrop.
        clip: true
        transform: Translate { x: root.swipeAtEnd ? 0 : root.shownX }
        shift: root.swipeAtEnd ? 0 : -root.shownX * root.backdropParallax
        overscan: root.backdropOverscan
    }
    // A swipe preview's backdrop: a neighbor's, sliding in beside the current one, or (`side` 0)
    // the landed post's, standing in over the stage's. It switches at once: no crossfade between
    // neighbors. The backdrop itself sits where the preview does, sized like the current one, so
    // nothing changes when the swipe lands; only a neighbor's clip reaches across the gap between
    // the posts to meet the current backdrop at a hairline (the blur's overscan fills that strip).
    component SwipeBackdrop: Item {
        id: swipeBackdrop
        property SwipePreview preview: null
        property int side: 0
        visible: preview.visible && root.backdropIn
        // The next one's covers the current backdrop from the gap on; the previous one's reaches
        // up to it.
        x: side > 0 ? preview.x - 24 : side < 0 ? preview.x : root.swipeAtEnd ? 0 : root.shownX
        width: side > 0 ? root.swipeTravel : side < 0 ? root.shownX - x : root.width
        height: root.height
        clip: true

        ViewerBackdrop {
            readonly property real at: swipeBackdrop.side !== 0 ? swipeBackdrop.preview.x : swipeBackdrop.x
            x: at - swipeBackdrop.x
            width: root.width
            height: parent.height
            source: swipeBackdrop.preview.thumbUrl
            quickLoadMs: 1000000
            shift: -at * root.backdropParallax
            overscan: root.backdropOverscan
        }
        Rectangle {
            visible: swipeBackdrop.side !== 0
            x: swipeBackdrop.side > 0 ? 0 : parent.width - width
            width: 1
            height: parent.height
            color: Qt.rgba(1, 1, 1, 0.15)
        }
    }
    SwipeBackdrop { preview: previousPreview; side: -1 }
    SwipeBackdrop { preview: nextPreview; side: 1 }
    SwipeBackdrop { preview: heldPreview }

    ViewerStage {
        id: stage
        anchors.fill: parent
        // Off during the flights (see the MouseArea at the bottom).
        enabled: root.morphPhase === "" && !root.closing
        // Hidden until the open is decided (the morph layer or finishEnter reveals it).
        mediaHidden: true
        post: root.stagePost
        library: root.library
        blurred: root.blurred
        slideshow: root.slideshow
        reservedRight: root.reserved
        cursorHidden: !root.controlsShown && !chrome.pointerOverControls
        slideX: root.shownX
        swiping: swipe.dragging
        onNavigateWheel: event => root.handleWheel(event)
        onTouchDrag: (phase, dx, dy) => root.handleTouchDrag(phase, dx, dy)
        onTouchDragCanceled: root.cancelTouchDrag()
        onTapped: position => {
            // A note's box takes the tap (NotesLayer pins its bubble).
            if (!notesLayer.visible || notesLayer.indexAt(position) < 0)
                root.toggleControls();
        }
        onFullscreenToggle: root.toggleFullscreen()
        onInteracted: root.revealControls()
    }

    // The neighbors on both sides during a trackpad swipe, and the post it landed on, standing in
    // until the stage shows it.
    component StagePreview: SwipePreview {
        width: root.width
        height: root.height
        library: root.library
        stage: root.stage // the id alone would be this property
        areaWidth: root.stage.width - root.reserved
        areaHeight: root.stage.height
        videoBarSpace: root.stage.videoBarSpace
    }
    StagePreview {
        id: previousPreview
        objectName: "swipePrevious"
        post: root.swipeMoving ? root.postAt(root.neighborIndices.previous) : null
        visible: post !== null && root.slideX > 0
        x: root.slideX - root.swipeSpan
    }
    StagePreview {
        id: nextPreview
        objectName: "swipeNext"
        post: root.swipeMoving ? root.postAt(root.neighborIndices.next) : null
        visible: post !== null && root.slideX < 0
        x: root.swipePlace(root.slideX + root.swipeSpan)
    }
    StagePreview {
        id: heldPreview
        post: root.swipeHeld
        visible: post !== null
        x: root.shownX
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
        TapHandler {
            enabled: root.closing && root.morphPhase === "leave"
            // An exclusive grab, so the press stops here (see the MouseArea at the bottom).
            gesturePolicy: TapHandler.WithinBounds
            onTapped: root.reopen()
        }
        // A blacklisted post flies blurred, as its tile and the stage draw it.
        layer.enabled: root.blurred
        layer.effect: MultiEffect {
            blurEnabled: true
            blur: 1.0
            blurMax: 64
            autoPaddingEnabled: false
            saturation: -0.3
            brightness: -0.12
        }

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

    // Gelbooru notes over the artwork. Above the flying copy, so the boxes are there from the
    // first frame of the open: during it they ride the flying image's box, then the stage's
    // zoomed and panned one. They show over the gallery thumb while the full image loads, and go
    // at once when the viewer closes.
    NotesLayer {
        id: notesLayer
        objectName: "notesLayer"
        anchors.fill: stage
        readonly property bool flying: root.morphPhase === "enter" && morphLayer.visible
        enabled: !flying // its touch TapHandler would let a press through (see the bottom MouseArea)
        visible: root.notesShown && notes.length > 0 && !root.closing && !root.blurred
                 && stage.post !== null && !stage.isVideo && !stage.failed
                 && (flying || (!stage.mediaHidden && (stage.ready || stage.previewReady)))
        transform: Translate { x: notesLayer.flying ? 0 : stage.slideX }
        notes: root.notes
        postWidth: stage.pw
        postHeight: stage.ph
        imageLeft: flying ? morphLayer.x - stage.x : stage.zoom.imageLeft
        imageTop: flying ? morphLayer.y - stage.y : stage.zoom.imageTop
        imageWidth: flying ? morphLayer.width : stage.zoom.displayWidth
        imageHeight: flying ? morphLayer.height : stage.zoom.displayHeight
        avoid: chrome.controlRects.map(r => ({ x: r.x + chrome.x - stage.x, y: r.y + chrome.y - stage.y,
                                                width: r.width, height: r.height }))
        rightInset: root.reserved
        backdrop: stage.artwork
    }

    // Outgoing image after a removal: downward drift, slight tilt and shrink, fade (480 ms).
    Item {
        id: departure
        objectName: "departure"
        anchors.fill: parent
        visible: false
        property alias src: depImage.source
        /// Whether the post leaves blurred. Set at the start: `root.blurred` is the next post's then.
        property bool blurred: false
        function start(stageItem) {
            blurred = root.blurred;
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
            Image {
                id: depImage
                anchors.fill: parent
                fillMode: Image.Stretch
                layer.enabled: departure.blurred
                layer.effect: MultiEffect {
                    blurEnabled: true
                    blur: 1.0
                    blurMax: 64
                    autoPaddingEnabled: false
                    saturation: -0.3
                    brightness: -0.12
                }
            }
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

    // Blacklisted post: one glass card over the blurred artwork.
    ViewerGlass {
        id: blacklistCard
        visible: root.blurred && root.morphPhase === "" && !root.closing
        transform: Translate { x: root.shownX }
        x: (parent.width - root.reserved - width) / 2
        y: (parent.height - height) / 2
        width: 300
        height: cardColumn.implicitHeight + 40
        radius: 16
        readonly property string tag: root.current ? (root.current.blacklistTag || "") : ""
        readonly property color tagColor: {
            const colors = { artist: Theme.red, character: Theme.green, copyright: Theme.pink,
                             metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99" };
            for (const group of root.tagGroups)
                for (const t of group.tags)
                    if (t.name === tag)
                        return colors[group.category] || Theme.blue;
            return tag.indexOf("rating:") === 0 ? Theme.textDim : Theme.blue;
        }
        // Clicks on the card stay on the card.
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        Column {
            id: cardColumn
            anchors.centerIn: parent
            width: parent.width - 48
            spacing: 8
            Icon { anchors.horizontalCenter: parent.horizontalCenter; name: "eye"; size: 22; color: Theme.text }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Blacklisted")
                color: Theme.text
                font.pixelSize: 15
                font.weight: Font.Medium
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                visible: blacklistCard.tag !== ""
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: blacklistCard.tag
                color: blacklistCard.tagColor
                font.pixelSize: 13
                font.family: Theme.fontFamily
            }
            Item { width: 1; height: 6 }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8
                PbButton {
                    text: qsTr("Show")
                    onClicked: { root.shownId = root.current ? root.current.id : ""; root.forceActiveFocus(); }
                }
                PbButton {
                    text: qsTr("Next")
                    variant: "quiet"
                    enabled: root.neighborIndices.next >= 0
                    onClicked: { root.move(1); root.forceActiveFocus(); }
                }
            }
        }
    }

    // Loading ring and failed-load retry.
    Timer { id: spinDelay; interval: 220; onTriggered: root.showSpinner = true }
    property bool showSpinner: false
    function _armSpinner() {
        if (_alive && stage.loading)
            spinDelay.restart();
    }
    Connections {
        target: stage
        // The first image starts out loading, so no change fires for it: arm the delay here too.
        Component.onCompleted: if (stage.loading) spinDelay.restart()
        function onLoadingChanged() {
            // Later: starting a timer advances every running animation at once. A swipe's slide could
            // land right here and switch the post while the stage is still updating `loading`,
            // which would then stay true.
            if (stage.loading)
                Qt.callLater(root._armSpinner);
            else {
                spinDelay.stop();
                root.showSpinner = false;
            }
        }
    }
    Rectangle {
        visible: root.showSpinner && stage.loading && !stage.mediaHidden && !root.blurred
        x: (parent.width - root.reserved) / 2 - 26
        y: parent.height / 2 - 26
        width: 52; height: 52; radius: 16
        color: Theme.viewerGlass; border.width: 1; border.color: Theme.glassBorder
        Spinner { anchors.centerIn: parent; size: 22 }
    }
    IconButton {
        visible: stage.failed && !stage.mediaHidden && !root.blurred
        x: (parent.width - root.reserved) / 2 - width / 2
        y: parent.height / 2 - height / 2
        iconName: "retry"
        label: qsTr("Retry")
        iconColor: "white"
        onClicked: { root._drawnPost = null; stage.retry(); root.forceActiveFocus(); }
    }

    ViewerChrome {
        id: chrome
        // The image uses the whole screen; its controls stay clear of the system bars.
        anchors.fill: parent
        anchors.topMargin: root.SafeArea.margins.top
        anchors.bottomMargin: root.SafeArea.margins.bottom
        anchors.leftMargin: root.SafeArea.margins.left
        anchors.rightMargin: root.SafeArea.margins.right
        controlsShown: root.controlsShown
        panelOpen: root.panelOpen
        canPrev: root.neighborIndices.previous >= 0 && !slideshow.active // its bar has them
        canNext: root.neighborIndices.next >= 0 && !slideshow.active
        favorite: root.isFavorite()
        albumOpen: root.albumOpen
        fullscreen: root.fullscreen
        reservedRight: root.reserved
        chromeIn: root.chromeIn
        motion: root.motion
        morphing: root.morphPhase !== "" || root.closing
        onBackClicked: root.requestClose()
        onPrevClicked: root.move(-1)
        onNextClicked: root.move(1)
        inQuickTarget: root.inQuickTarget
        quickTargetName: root.quickTarget.name || ""
        onAlbumClicked: root.toggleAlbum(false)
        onFavoriteClicked: root.toggleFavorite()
        onDownloadClicked: root.download()
        onExternalClicked: root.openExternal(false)
        onCopyLinkClicked: root.copyLink()
        canCopyMd5: Prefs.developerMode && !!root.current && !!root.current.md5
        onCopyMd5Clicked: root.copyMd5()
        onFullscreenClicked: root.toggleFullscreen()
        onPanelClicked: root.toggleDetails()
        hasNotes: root.notes.length > 0
        notesShown: root.notesShown
        onNotesClicked: root.toggleNotes()
        onMoreClicked: anchor => moreMenu.show(anchor, anchor.width, anchor.height, root.moreItems(),
                                               id => root.moreAction(id))
    }
    ContextMenu { id: moreMenu }

    SidePanel {
        id: side
        post: root.current
        tagGroups: root.tagGroups
        fileSize: root.probedSize
        panelWidth: root.panelWidth
        reserved: root.reserved
        open: root.panelOpen && !Shell.compact
        opacity: root.morphPhase !== "" || root.closing ? 0 : 1
        Behavior on opacity { MorphNumber {} }
        onTagActivated: (tag, mode, anchor) => root.tagActivated(tag, mode, anchor)
        onOpenOriginalPost: root.openExternal(false)
        onOpenCopy: id => root.openCopy(id)
        onWidthEdited: w => { root.resizing = true; root.setPanelWidth(w); resizeDone.restart(); }
    }
    DetailsSheet {
        id: detailsSheet
        post: root.current
        tagGroups: root.tagGroups
        fileSize: root.probedSize
        // Closed by widening the window past the phone layout, it goes on as the side panel.
        onAboutToHide: if (Shell.compact) root.panelOpen = false
        onClosed: root.forceActiveFocus()
        // The sheet goes, so what the tag opens (or the toast about it) is seen.
        onTagActivated: (tag, mode) => { root.panelOpen = false; root.tagActivated(tag, mode, null); }
        onOpenOriginalPost: root.openExternal(false)
        onOpenCopy: id => root.openCopy(id)
    }
    Timer { id: resizeDone; interval: 200; onTriggered: root.resizing = false }

    VideoBar {
        id: videoBar
        property bool hovered: barHover.hovered
        visible: stage.videoPlayable && opacity > 0.01 && !root.blurred
        surface: stage.videoSurface
        shown: (root.controlsShown || !stage.videoSurface.playing && !slideshow.active) && root.morphPhase === "" && !root.closing
        objectName: "videoBar"
        width: Shell.compact ? parent.width - 24 : Math.min(760, parent.width - root.reserved - 48)
        x: (parent.width - root.reserved - width) / 2
        y: parent.height - height - 20 - root.SafeArea.margins.bottom
        HoverHandler { id: barHover }
    }
    ViewerSlideshow {
        id: slideshow
        anchors.fill: parent
        viewer: root
        stage: root.stage
        menuOpen: moreMenu.visible
    }

    // Zoom readout.
    Rectangle {
        id: badge
        property bool shown: false
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.horizontalCenterOffset: -root.reserved / 2
        y: parent.height - 48 - root.SafeArea.margins.bottom - (slideshow.active ? 58 : 0) // over its bar
        width: badgeText.implicitWidth + 22
        height: 26
        radius: 8
        color: "#a014171b"
        opacity: shown ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Text { id: badgeText; textFormat: Text.PlainText; anchors.centerIn: parent; text: stage.zoom.percent + "%"; color: "#bbc5d4"; font.pixelSize: 11 }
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
