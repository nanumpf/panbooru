import QtQuick
import QtQuick.Effects
import Panbooru

// The artwork: still image (display/sample recipe, upgraded to the original when zoom needs it),
// animated GIF/WebP (through the loopback stream URL) or video, with zoom/pan input.
// Fills the viewer; zoom math lives in ZoomController (fit baseline, 100%/2x double-click, clamps).
Item {
    id: root

    property var post: null
    /// Posts of favorites/albums are library items (originals); Gelbooru search posts are remote.
    property bool library: false
    property string viewerSize: MediaLogic.viewerSize()
    /// Width taken by the open details panel (only reduces the fit area while not zoomed).
    property real reservedRight: 0
    /// Space kept free at the bottom for the video bar.
    property real videoBarSpace: 84
    property bool cursorHidden: false
    property int direction: 1
    /// Hidden while the open/close morph layer stands in for the artwork.
    property bool mediaHidden: false
    /// Tag blacklist: the post is drawn as its thumbnail, blurred and dimmed, in the artwork's box
    /// (the media keeps loading underneath so Show is instant). Video does not autoplay, and zoom
    /// and pan are off.
    property bool blurred: false
    /// The viewer's ViewerSlideshow: it decides over a video's playback while it is active.
    property var slideshow: null
    /// Horizontal offset of a trackpad swipe in progress (the viewer drives it).
    property real slideX: 0
    /// A trackpad swipe holds the post: its wheel events are the viewer's until the fingers lift,
    /// whatever keys go down meanwhile.
    property bool swiping: false
    onSwipingChanged: if (swiping) _swiped = true
    /// The last scroll was a swipe: what momentum still comes is the swipe's.
    property bool _swiped: false
    /// A plain wheel event at the initial zoom (or on a video / blurred post): swipe or step.
    signal navigateWheel(var event)
    /// Phone layout: one tap (never the first of a double tap).
    signal tapped(point position)
    /// Phone layout: one finger dragged over the stage where it does not pan. `phase` as in a
    /// trackpad gesture (ScrollBegin, ScrollUpdate, ScrollEnd), `dx`, `dy` since the last call.
    signal touchDrag(int phase, real dx, real dy)
    /// The drag ended without a lift-off (a second finger, a grab taken away).
    signal touchDragCanceled()
    /// Box of the displayed artwork in this item's coordinates (the morph lands on it).
    function displayRect() {
        return { left: zoomCtl.imageLeft, top: zoomCtl.imageTop,
                 width: zoomCtl.displayWidth, height: zoomCtl.displayHeight };
    }

    readonly property alias zoom: zoomCtl
    /// The drawn artwork (the viewer's note bubbles blur it behind them).
    readonly property alias artwork: content
    readonly property alias player: videoSurface.player
    readonly property alias animation: anim
    readonly property alias videoSurface: videoSurface
    readonly property bool isVideo: post !== null && post.kind === "video"
    readonly property bool videoPlayable: isVideo && MediaLogic.playable(post.mediaType || "")
    readonly property bool animated: post !== null && !isVideo && MediaLogic.isAnimatedMedia(post.mediaType || "")
    readonly property bool unsupported: isVideo && !videoPlayable
    readonly property string mediaBase: post ? MediaLogic.mediaBaseFor(post, library) : ""
    readonly property string thumbUrl: post && mediaBase ? Api.image(MediaLogic.thumbPath(post, library)) : ""
    readonly property bool failed: videoPlayable ? videoSurface.failed : (fg.status === Image.Error || (animated && (anim.status === Image.Error || _animatedFailed)))
    readonly property bool loading: !unsupported && !failed && (videoPlayable ? videoSurface.waiting : !ready)
    readonly property bool ready: videoPlayable ? videoSurface.ready
        : animated ? anim.status === Image.Ready
        : fg.status === Image.Ready
    readonly property string backdropUrl: thumbUrl
    property bool _retrying: false
    // Animated GIF/WebP: the original is downloaded to a cache file (AnimatedImage cannot use the
    // image provider or our cookie), then played from there.
    property string animatedFile: ""
    property string _animatedFor: ""
    
    onMediaBaseChanged: fetchAnimated()
    function fetchAnimated() {
        animatedFile = "";
        // What came, or still comes, of the animation before says nothing about this one.
        _animatedFor = "";
        _animatedFailed = false;
        if (!animated || !mediaBase)
            return;
        const base = mediaBase;
        _animatedFor = base;
        ViewerSupport.fetchToFile(base, function (url) {
            if (root._animatedFor === base)
                root.animatedFile = url;
            if (!url && root._animatedFor === base)
                root._animatedFailed = true;
        });
    }
    property bool _animatedFailed: false
    readonly property real pw: post ? Math.max(post.width, 1) : 1
    readonly property real ph: post ? Math.max(post.height, 1) : 1

    signal fullscreenToggle()
    signal interacted()

    function withRecipe(base, recipe) {
        return base + (base.indexOf("?") >= 0 ? "&" : "?") + "recipe=" + recipe;
    }
    function retry() {
        if (videoPlayable) {
            videoSurface.retry();
            return;
        }
        _retrying = true;
        fetchAnimated();
        Qt.callLater(function () { root._retrying = false; });
    }

    // Still-image sources: library items and the "original" setting load the original directly.
    readonly property bool wantOriginalFirst: library || viewerSize === "original"
    readonly property string fgSource: {
        const path = _retrying ? "" : stillPath(post);
        return path ? Api.image(path) : "";
    }
    /// Path of the still image the stage loads first for `p` ("" for video, animated or no media).
    /// The viewer preloads neighbors through the same path.
    function stillPath(p) {
        if (!p || p.kind === "video" || MediaLogic.isAnimatedMedia(p.mediaType || ""))
            return "";
        const base = MediaLogic.mediaBaseFor(p, library);
        if (!base)
            return "";
        return wantOriginalFirst ? base : (MediaLogic.samplePath(p, library) || withRecipe(base, "sample"));
    }
    readonly property bool upgrade: !wantOriginalFirst && zoomCtl.needsOriginal && fg.status === Image.Ready
    readonly property string origSource: upgrade ? Api.image(mediaBase) : ""
    // The original file has been fetched (or read from the library): its size is known on disk.
    readonly property bool originalOnDisk: videoPlayable ? videoSurface.resolved
        : animated ? animatedFile !== ""
        : (orig.status === Image.Ready || (wantOriginalFirst && fg.status === Image.Ready))

    ZoomController {
        id: zoomCtl
        imageWidth: root.post ? Math.max(root.post.width, 1) : 1
        imageHeight: root.post ? Math.max(root.post.height, 1) : 1
        areaHeight: Math.max(1, root.height - (root.videoPlayable ? root.videoBarSpace : 0))
        property real lastManualWidth: root.width
        // Not while a zoom spring or a thrown pan runs: the area changes once the image is at
        // rest, where the switch (and the pan that makes up for it) does not show.
        function syncArea() {
            if (moving)
                return;
            const target = manual ? root.width : Math.max(1, root.width - root.reservedRight);
            if (target === areaWidth)
                return;
            const wasManual = target === root.width && root.reservedRight > 0
                && areaWidth !== root.width;
            areaWidth = target;
            if (wasManual)
                panBy(-root.reservedRight / 2, 0);
        }
        onZoomChanged: syncArea()
        onMovingChanged: syncArea()
    }
    Connections {
        target: root
        function onWidthChanged() { zoomCtl.syncArea(); }
        function onReservedRightChanged() { zoomCtl.syncArea(); }
        function onVideoPlayableChanged() { zoomCtl.syncArea(); }
    }
    Component.onCompleted: zoomCtl.syncArea()

    // --- held still -------------------------------------------------------------------------
    // The last painted still stays on screen, at its old box, while the next post's preview loads,
    // so navigating never flashes black or slides (web client `held` / `ghost`).
    readonly property int quickLoadMs: 120
    readonly property bool animatedShown: animated && anim.status === Image.Ready
    readonly property bool previewReady: preview.status === Image.Ready
    function hold() {
        heldImage.source = "";
        // Drawn sharp: never a blurred one.
        if (!post || isVideo || animated || blurred)
            return;
        const src = orig.status === Image.Ready ? orig : fg.status === Image.Ready ? fg : null;
        if (!src)
            return;
        heldImage.sourceSize = src.sourceSize;
        heldImage.source = src.source;
        heldImage.x = imageBox.x;
        heldImage.y = imageBox.y;
        heldImage.width = imageBox.width;
        heldImage.height = imageBox.height;
        heldImage.postId = post.id;
    }
    Image {
        id: heldImage
        objectName: "heldImage"
        transform: Translate { x: root.slideX }
        property string postId: ""
        visible: source.toString() !== "" && status === Image.Ready && !root.mediaHidden
                 && root.post !== null && root.post.id !== postId
                 && !root.ready && !root.previewReady
        asynchronous: false
        cache: true
        smooth: true
        fillMode: Image.Stretch
    }
    onReadyChanged: if (ready) heldImage.source = ""

    // --- content ---------------------------------------------------------------------------
    Item {
        id: content
        transform: Translate { x: root.slideX }
        anchors.fill: parent
        opacity: root.mediaHidden || root.blurred ? 0 : 1

        // Still / animated image box, positioned by the zoom controller.
        Item {
            id: imageBox
            visible: !root.isVideo && root.post !== null
            x: zoomCtl.imageLeft
            y: zoomCtl.imageTop
            width: zoomCtl.displayWidth
            height: zoomCtl.displayHeight

            // Gallery thumb under the full image until the full image has faded in.
            Image {
                id: preview
                anchors.fill: parent
                source: root.isVideo ? "" : root.thumbUrl
                fillMode: Image.Stretch
                visible: !root.isVideo && fg.opacity < 1 && !root.animatedShown
                sourceSize: Qt.size(320, 320)
            }
            // The sample (or original): fades in over the preview unless it was already decoded
            // (a cache hit within QUICK_LOAD_MS), which shows at once like the web client.
            Image {
                id: fg
                anchors.fill: parent
                source: root.fgSource
                asynchronous: true
                // Cached so the held copy on navigation reuses the decoded pixmap without a reload.
                cache: true
                smooth: true
                fillMode: Image.Stretch
                opacity: 0
                sourceSize: Qt.size(Math.min(root.pw, 4096), Math.min(root.ph, 4096))
                property double attachedAt: 0
                onSourceChanged: {
                    fgFade.stop();
                    opacity = 0;
                    attachedAt = Date.now();
                    if (status === Image.Ready)
                        opacity = 1;
                }
                onStatusChanged: {
                    if (status !== Image.Ready)
                        return;
                    if (Date.now() - attachedAt < root.quickLoadMs) {
                        fgFade.stop();
                        opacity = 1;
                    } else {
                        fgFade.restart();
                    }
                }
                NumberAnimation {
                    id: fgFade
                    target: fg; property: "opacity"; to: 1; duration: 360
                    easing.type: Easing.BezierSpline; easing.bezierCurve: [0.16, 1, 0.3, 1, 1, 1]
                }
            }
            Image {
                id: orig
                anchors.fill: parent
                source: root.origSource
                asynchronous: true
                cache: true
                smooth: true
                fillMode: Image.Stretch
                opacity: status === Image.Ready ? 1 : 0
                sourceSize: {
                    const w = root.pw, h = root.ph;
                    const f = Math.min(1, 8192 / Math.max(w, h));
                    return Qt.size(Math.round(w * f), Math.round(h * f));
                }
            }
            AnimatedImage {
                id: anim
                anchors.fill: parent
                source: root.animated && !root._retrying ? root.animatedFile : ""
                playing: true
                cache: false
                smooth: true
                fillMode: Image.Stretch
            }
        }

        VideoSurface {
            id: videoSurface
            visible: root.videoPlayable
            x: 0
            y: 0
            width: Math.max(1, root.width - root.reservedRight)
            height: Math.max(1, root.height - root.videoBarSpace)
            // One instance for the stage's life; it reloads whenever mediaBase changes.
            post: root.post || ({ id: "" })
            mediaBase: root.videoPlayable ? root.mediaBase : ""
            posterUrl: root.videoPlayable ? root.thumbUrl : ""
            slideshow: root.slideshow !== null && root.slideshow.active
            loop: !slideshow || !Prefs.slideshowVideosToEnd
            forceMuted: slideshow && !Prefs.slideshowVideosToEnd
            holdPlayback: root.blurred || slideshow && root.slideshow.controller.standing
            playbackToggle: slideshow ? () => root.slideshow.toggle() : null
            onFullscreenToggle: root.fullscreenToggle()
            onInteracted: root.interacted()
        }
    }

    Item {
        id: blurBox
        transform: Translate { x: root.slideX }
        visible: root.blurred && !root.mediaHidden && root.post !== null
        x: zoomCtl.imageLeft
        y: zoomCtl.imageTop
        width: zoomCtl.displayWidth
        height: zoomCtl.displayHeight
        clip: true
        Image {
            id: blurSource
            anchors.fill: parent
            visible: false
            source: blurBox.visible ? root.thumbUrl : ""
            sourceSize: Qt.size(64, 64)
            fillMode: Image.Stretch
            asynchronous: true
            cache: true
            smooth: true
        }
        MultiEffect {
            anchors.fill: parent
            source: blurSource
            blurEnabled: true
            blur: 1.0
            blurMax: 64
            autoPaddingEnabled: false
            saturation: -0.3
            brightness: -0.12
        }
    }

    Text {
        anchors.centerIn: parent
        transform: Translate { x: root.slideX }
        visible: root.unsupported && !root.blurred
        text: qsTr("This file can't be played in the viewer.")
        color: Theme.textDim
        font.pixelSize: Theme.fontSize + 1
    }

    readonly property string postId: post ? String(post.id) : ""
    onPostIdChanged: zoomCtl.reset()

    // Plain wheel / two-finger scroll: pans when zoomed in (never navigates then); at the initial
    // zoom, and on videos and blurred posts, it goes to the viewer, which swipes or steps posts.
    // A MouseArea, not a WheelHandler: that one drops events without vertical delta (the zero-delta
    // ScrollBegin, purely horizontal swipes, tilt wheels). Below `input`, whose Cmd/Ctrl handler
    // zooms first; on the untranslated root, so it stays under the cursor while the art slides.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        enabled: !root.mediaHidden
        onWheel: event => {
            if (event.modifiers !== Qt.NoModifier && !root.swiping) {
                event.accepted = false;
                return;
            }
            if (!root.isVideo && !root.blurred && !zoomCtl.atBaseline) {
                if (!zoomCtl.canPan)
                    return;
                const px = event.pixelDelta;
                if (px.x !== 0 || px.y !== 0)
                    zoomCtl.panBy(px.x, px.y);
                else
                    zoomCtl.panBy(event.angleDelta.x / 2, event.angleDelta.y / 2);
                return;
            }
            root.navigateWheel(event);
        }
    }

    // --- input (stills and animated media) -------------------------------------------------
    Item {
        id: input
        anchors.fill: parent
        enabled: !root.isVideo && !root.blurred

        HoverHandler {
            id: hover
            cursorShape: root.cursorHidden ? Qt.BlankCursor
                : drag.active ? Qt.ClosedHandCursor
                : zoomCtl.canPan ? Qt.OpenHandCursor : Qt.ArrowCursor
        }
        TapHandler {
            onDoubleTapped: point => {
                if (!root.ready)
                    return;
                // Back to the fit while the details panel is open: at once. The fit then is the
                // one beside the panel, which a spring to the full-width fit would only reach
                // with a hop at the end.
                if (!zoomCtl.atBaseline && root.reservedRight > 0)
                    zoomCtl.reset();
                else
                    zoomCtl.doubleClick(point.position.x, point.position.y);
            }
        }
        DragHandler {
            id: drag
            target: null
            // At the first zoom a finger on a phone swipes to another post instead.
            enabled: zoomCtl.canPan && !(Shell.compact && zoomCtl.atBaseline)
            property real lastX: 0
            property real lastY: 0
            // False for a finger taken over from the pinch: its press point is unknown (0, 0), so
            // it pans from where it is first seen.
            property bool placed: true
            // The controller follows the pointer, gives way past an edge, and on release lets
            // the image glide on or spring back (ZoomController, "Motion").
            onActiveChanged: {
                lastX = 0;
                lastY = 0;
                placed = root.pressKnown(centroid);
                if (active)
                    zoomCtl.dragBegin();
                else
                    zoomCtl.dragEnd(Date.now());
            }
            onTranslationChanged: {
                if (!active)
                    return;
                if (placed)
                    zoomCtl.dragBy(translation.x - lastX, translation.y - lastY, Date.now());
                placed = true;
                lastX = translation.x;
                lastY = translation.y;
            }
        }
        PinchHandler {
            id: pinch
            target: null
            property real last: 1
            minimumScale: 0.05
            maximumScale: 50
            onActiveChanged: last = 1
            onActiveScaleChanged: {
                if (active && last > 0) {
                    zoomCtl.pinchBy(centroid.position.x, centroid.position.y, activeScale / last);
                    last = activeScale;
                }
            }
        }
        // Cmd (macOS) / Ctrl + wheel zooms.
        WheelHandler {
            acceptedModifiers: Qt.ControlModifier
            enabled: !root.swiping
            onWheel: event => {
                // The momentum after a swipe may begin with a ScrollBegin of its own.
                if (event.phase === Qt.ScrollUpdate || event.phase === Qt.NoScrollPhase)
                    root._swiped = false;
                if (!root._swiped)
                    zoomCtl.wheel(point.position.x, point.position.y, -event.angleDelta.y);
            }
        }
    }
    // --- phone layout: taps and swipes, on every kind of post -------------------------------
    TapHandler {
        enabled: Shell.compact && !root.mediaHidden
        exclusiveSignals: TapHandler.SingleTap | TapHandler.DoubleTap
        onSingleTapped: eventPoint => root.tapped(eventPoint.position)
        onDoubleTapped: if (root.isVideo) root.fullscreenToggle()
    }
    /// Qt reports no press point (0, 0) for the finger that a pinch leaves on the screen when a drag
    /// handler takes it over.
    function pressKnown(centroid) {
        return centroid.pressPosition.x !== 0 || centroid.pressPosition.y !== 0;
    }
    // Qt also sends hover handlers a mouse position for each touch, during it and with the frame
    // after it, and does not say so.
    function touchExplains(scenePoint) {
        return finger.active || Date.now() - finger.liftedAt < 300
            || Math.abs(scenePoint.x - finger.last.x) < 1 && Math.abs(scenePoint.y - finger.last.y) < 1;
    }
    PointHandler {
        id: finger
        property point last: Qt.point(-1, -1)
        property real liftedAt: 0
        acceptedDevices: PointerDevice.TouchScreen
        onPointChanged: if (active) last = point.scenePosition
        property bool swiped: false
        onActiveChanged: {
            swiped = false;
            if (!active)
                liftedAt = Date.now();
        }
    }
    // A finger that already swipes, joined by a second one: PinchHandler does not take up a finger
    // another handler holds, so the zoom follows the two from here.
    PointHandler {
        id: secondFinger
        property real spread: 0
        acceptedDevices: PointerDevice.TouchScreen
        // Only from a swipe on: earlier it would track the first finger.
        enabled: finger.swiped && input.enabled
        onActiveChanged: spread = 0
        onPointChanged: zoomBySpread()
        function zoomBySpread() {
            if (!active || !finger.active)
                return;
            const a = finger.point.position, b = point.position;
            const now = Math.max(1, Math.hypot(b.x - a.x, b.y - a.y));
            if (spread > 0)
                zoomCtl.pinchBy((a.x + b.x) / 2, (a.y + b.y) / 2, now / spread);
            spread = now;
        }
    }
    Connections {
        target: finger
        function onPointChanged() { secondFinger.zoomBySpread(); }
    }
    DragHandler {
        id: touchSwipe
        target: null
        acceptedDevices: PointerDevice.TouchScreen
        enabled: Shell.compact && !root.mediaHidden
                 && (active || root.isVideo || root.blurred || zoomCtl.atBaseline)
        property point last
        property bool placed: true // as in `drag`
        property bool following: false
        onActiveChanged: {
            if (!active) {
                Qt.callLater(finish, false); // when no grab change told how it ended
                return;
            }
            following = true;
            finger.swiped = true;
            last = centroid.pressPosition;
            placed = root.pressKnown(centroid);
            root.touchDrag(Qt.ScrollBegin, 0, 0);
            if (placed) // else its position is not up to date yet either
                follow();
        }
        // A second finger ends the drag too: only the finger's own lift-off is a release.
        onGrabChanged: (transition, eventPoint) => {
            if (transition === PointerDevice.UngrabExclusive || transition === PointerDevice.CancelGrabExclusive)
                finish(eventPoint.state === EventPoint.Released);
        }
        function finish(lifted) {
            if (!following || active)
                return;
            following = false;
            if (lifted)
                root.touchDrag(Qt.ScrollEnd, 0, 0);
            else
                root.touchDragCanceled();
        }
        onCentroidChanged: if (active) follow()
        function follow() {
            const p = centroid.position;
            if (!placed) {
                placed = true;
                last = p;
                return;
            }
            if (p.x === last.x && p.y === last.y)
                return;
            const dx = p.x - last.x, dy = p.y - last.y;
            last = p;
            root.touchDrag(Qt.ScrollUpdate, dx, dy);
        }
    }
    HoverHandler {
        enabled: root.isVideo
        cursorShape: root.cursorHidden ? Qt.BlankCursor : Qt.ArrowCursor
    }
}
