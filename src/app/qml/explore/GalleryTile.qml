import QtQuick
import QtQuick.Effects
import QtQuick.Shapes
import Panbooru

// One gallery thumbnail: squircle image, selection outline, actions (album, heart: shown on
// hover, and kept visible while the post is in the armed album / a favorite), state badges on the
// image (reviewed frontier, last viewed), media-type badge, booru icon (Multi-Booru), selection
// badge and the failed-thumbnail retry.
// What few tiles show (badges, the reveal eye, retry) is made only when shown: a resize moves every
// tile on each frame, and hidden items would move and lay out their text along.
// Dumb on purpose: Gallery decides what every gesture means and reacts to the signals.
//
// Retry policy (UI Decisions section 3): a failed thumbnail is retried once after 1 s; if that
// fails too, a retry icon replaces the image so the rest of the gallery stays usable. When another
// copy of the post has come meanwhile (`post.betterThumb`), a failed one asks for that copy's.
//
// Tag blacklist (docs/features/tag-blacklist.md, "Albums and Favorites: blur"): `blurred` draws
// the thumbnail decoded small, scaled up and blurred, with a small glass eye that widens to a
// "Show" pill on hover (`revealClicked`). Clicks elsewhere, selection, drag and the actions work
// as on any tile.
Item {
    id: root

    required property var post
    property bool favorite: false          // keeps the filled heart visible (off in Favorites)
    property bool heartFilled: favorite
    property bool selected: false
    property bool selecting: false
    property bool lastViewed: false        // eye badge
    property bool frontier: false          // "Reviewed up to here" badge
    property var boorus: []                // [{id, name, icon}], the acted one first; none outside Multi-Booru
    property bool inTarget: false          // in the view's armed album
    property string targetName: ""
    property bool library: false
    property bool dragEnabled: true
    property bool blurred: false           // blacklisted and not revealed on this page

    signal clicked(var modifiers)
    signal albumClicked(Item anchor)
    signal heartClicked()
    signal menuRequested(real x, real y)
    signal dragStarted()
    /// Where the press that became the current drag went down, in this tile's coordinates.
    readonly property point dragPressPosition: dragHandler.centroid.pressPosition
    signal hoverStarted()
    signal revealClicked()
    /// The thumbnail failed and the post has another copy's: the gallery hands it over in `post`.
    signal betterThumbWanted()
    signal longPressed()               // phone layout: press and hold without moving

    readonly property bool hovered: hover.hovered
    /// Where the album picker opens for this tile (its book-image button).
    readonly property Item albumAnchor: albumButton
    /// The decoded thumb (source + decode size), so the viewer's open morph reuses the cached pixmap.
    readonly property url thumbSource: image.source
    readonly property size thumbSize: image.sourceSize
    readonly property bool thumbReady: image.status === Image.Ready
    // No hover on touch: the phone layout has the selection bar and long-press menus instead.
    readonly property bool actionsShown: !Shell.compact && (hover.hovered || activeFocus || albumButton.activeFocus)
                                         || heartButton.activeFocus
    readonly property string kind: {
        if (post.kind === "video")
            return "film";
        const type = post.mediaType || "";
        if (type.indexOf("gif") >= 0 || type.indexOf("webp") >= 0 || type.indexOf("apng") >= 0
                || post.kind === "animated")
            return "animate";
        return "";
    }

    property int _retries: 0
    property int _nonce: 0
    property bool broken: false

    /// The gallery reuses tiles for other posts: forget the retry state and focus of the old one.
    function resetForReuse() {
        retryTimer.stop();
        _retries = 0;
        _nonce = 0;
        broken = false;
        visualFocusHint = false;
        if (activeFocus)
            focus = false;
    }

    readonly property bool _betterThumb: post.betterThumb === true
    on_BetterThumbChanged: if (_betterThumb) Qt.callLater(_takeBetterThumb)
    /// Runs later (never inside the binding or load that led here), so it looks again whether the
    /// tile still shows a failed thumbnail.
    function _takeBetterThumb() {
        if (!_betterThumb || !(broken || retryTimer.running || image.status === Image.Error))
            return;
        retryTimer.stop();
        broken = true; // no source until the new one is there
        betterThumbWanted();
        _retries = 0;
        _nonce = 0;
        broken = false;
    }

    readonly property real _dpr: Screen.devicePixelRatio

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: post.label !== undefined ? post.label : (post.tags || []).slice(0, 8).join(" ")
    Accessible.onPressAction: root.clicked({ shift: false, ctrl: false, meta: false })

    /// What the thumbnail shows: Gelbooru's own thumbnail for remote posts (MediaLogic.thumbPath),
    /// never the original, decoded at the post's decodeWidth x decodeHeight (JustifiedRowsModel
    /// keeps that per post while the tile only changes a little, so a relayout hits the decode
    /// cache) or, without them, a little above the tile's size. One binding, so a tile that gets
    /// another post asks for the new post at its own size, never a mix of old and new.
    readonly property var _thumb: {
        const id = post.id || "";
        const w = Math.max(64, Math.ceil((post.decodeWidth || width * 1.15) * _dpr));
        const h = Math.max(64, Math.ceil((post.decodeHeight || height * 1.15) * _dpr));
        if (broken || !id) // a spare tile of the row's pool has no post
            return { id: id, source: "", width: w, height: h };
        const path = MediaLogic.thumbPath(post, library);
        if (!path)
            return { id: id, source: "", width: w, height: h };
        return { id: id, width: w, height: h,
                 source: Api.image(_nonce > 0 ? path + (path.indexOf("?") >= 0 ? "&" : "?") + "retry=" + _nonce : path) };
    }
    property string _thumbPostId: ""
    on_ThumbChanged: _applyThumb()
    Component.onCompleted: _applyThumb()
    /// Each change of source or size starts a load. The same post at a new size keeps its
    /// thumbnail on screen until the new decode is there; another post never shows the old one's,
    /// and is asked for once, at its own size.
    function _applyThumb() {
        const t = _thumb;
        const same = t.id !== "" && t.id === _thumbPostId;
        _thumbPostId = t.id;
        image.retainWhileLoading = same;
        const sourceChanges = String(image.source) !== String(t.source);
        const sizeChanges = image.sourceSize.width !== t.width || image.sourceSize.height !== t.height;
        if (sourceChanges && sizeChanges && !same)
            image.source = "";
        image.sourceSize = Qt.size(t.width, t.height);
        image.source = t.source;
    }

    HoverHandler {
        id: hover
        onHoveredChanged: if (hovered) root.hoverStarted()
    }

    SquircleImage {
        id: image
        anchors.fill: parent
        radius: Theme.tileRadius
        // source, sourceSize and retainWhileLoading are set by _applyThumb.
        onStatusChanged: {
            if (status !== Image.Error)
                return;
            if (root._betterThumb) {
                Qt.callLater(root._takeBetterThumb);
            } else if (root._retries === 0) {
                root._retries = 1;
                retryTimer.start();
            } else {
                root.broken = true;
            }
        }
    }

    // Blur layer: the same thumbnail decoded at a few dozen pixels (its own small cache entry, so
    // it never holds the full decode), scaled up and blurred inside the squircle.
    Loader {
        anchors.fill: parent
        active: root.blurred && !root.broken && image.source.toString() !== ""
        sourceComponent: SquircleMask {
            radius: Theme.tileRadius
            Image {
                id: small
                anchors.fill: parent
                visible: false
                source: image.source
                sourceSize: Qt.size(32, 32)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: true
                smooth: true
            }
            MultiEffect {
                anchors.fill: parent
                source: small
                blurEnabled: true
                blur: 1.0
                blurMax: 64
                autoPaddingEnabled: false
                saturation: -0.3
            }
            Rectangle { anchors.fill: parent; color: "#66101318" }
        }
    }

    Timer {
        id: retryTimer
        interval: 1000
        onTriggered: root._nonce += 1
    }

    // Selection outline (UI Decisions section 23: inset, follows the squircle). Other states are
    // icon badges.
    Loader {
        anchors.fill: parent
        active: root.selected
        // A ShapePath only renders as a direct child of a Shape, so each ring is its own Shape.
        sourceComponent: Item {
            id: rings
            readonly property var list: MediaLogic.outlineRings(root.width, root.height,
                                                                 [{ key: "selected", color: "#bfd3f5" }],
                                                                 Theme.tileRadius)
            Repeater {
                model: rings.list
                delegate: Shape {
                    required property var modelData
                    anchors.fill: parent
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeColor: modelData.stroke
                        strokeWidth: 2
                        fillColor: "transparent"
                        joinStyle: ShapePath.RoundJoin
                        PathSvg { path: modelData.colorPath }
                    }
                    ShapePath {
                        strokeColor: Qt.rgba(0, 0, 0, 0.55)
                        strokeWidth: 2
                        fillColor: "transparent"
                        joinStyle: ShapePath.RoundJoin
                        PathSvg { path: modelData.shadePath }
                    }
                }
            }
        }
    }

    // Whole-tile click / context menu / drag. Sits below the action buttons.
    MouseArea {
        id: body
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: mouse => {
            if (mouse.button === Qt.RightButton) {
                root.menuRequested(mouse.x, mouse.y);
                return;
            }
            root.forceActiveFocus(Qt.MouseFocusReason);
            root.clicked({ shift: (mouse.modifiers & Qt.ShiftModifier) !== 0,
                           ctrl: (mouse.modifiers & Qt.ControlModifier) !== 0,
                           meta: (mouse.modifiers & Qt.MetaModifier) !== 0 });
        }
        // Qt maps Cmd to ControlModifier on macOS and Ctrl to MetaModifier; both toggle.
        // A press that moves becomes the gallery's flick and cancels this, so a scroll never
        // long-presses. Desktop keeps press-and-hold as a click.
        onPressAndHold: mouse => {
            // pressAndHold carries no `button` (NoButton); the held one is in `buttons`.
            if (Shell.compact && (mouse.buttons & Qt.LeftButton))
                root.longPressed();
            else
                mouse.accepted = false;
        }
    }

    DragHandler {
        id: dragHandler
        target: null
        enabled: root.dragEnabled && !root.broken
        acceptedButtons: Qt.LeftButton
        onActiveChanged: if (active) root.dragStarted()
    }

    // Blacklisted: glass eye in the middle; on hover it widens to "Show", which reveals the post
    // in place (the page keeps it revealed until it is left).
    Loader {
        anchors.centerIn: parent
        active: root.blurred && !root.broken
        sourceComponent: Rectangle {
            id: reveal
            readonly property bool open: root.hovered || revealArea.activeFocus
            height: 30
            radius: 15
            width: open ? revealRow.implicitWidth + 24 : 30
            color: revealArea.containsMouse ? "#d9292e3b" : "#b3101318"
            border.width: 1
            border.color: "#1affffff"
            clip: true
            Behavior on width { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Show")
            Accessible.onPressAction: root.revealClicked()
            Row {
                id: revealRow
                anchors.centerIn: parent
                spacing: 6
                Icon { name: "eye"; size: 15; color: Theme.text; anchors.verticalCenter: parent.verticalCenter }
                Text {
                    visible: reveal.open
                    text: qsTr("Show")
                    color: Theme.text
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
            MouseArea {
                id: revealArea
                anchors.fill: parent
                hoverEnabled: true
                enabled: reveal.open || Shell.compact   // the eye reveals on tap on touch
                cursorShape: Qt.PointingHandCursor
                onClicked: root.revealClicked()
            }
        }
    }

    // Selection badge (top-left).
    Loader {
        x: 9; y: 9
        active: root.selected
        sourceComponent: Rectangle {
            width: 20; height: 20; radius: 10
            color: "#bfd3f5"
            Icon {
                anchors.centerIn: parent
                name: "check"
                size: 12
                color: "#172238"
            }
        }
    }

    // The booru the post is from (top-left, right of the selection badge): its icon with rounded corners
    // right on the image, and "+N" when N other boorus have the post too. Resting the pointer on it
    // names them all.
    Loader {
        x: root.selected ? 36 : 8
        y: 10
        active: root.boorus.length > 0 && !root.broken
        sourceComponent: Item {
            id: booruBadge
            objectName: "booruBadge"
            readonly property var first: root.boorus.length > 0 ? root.boorus[0] : null
            readonly property string names: root.boorus.map(b => b.name).join(", ")
            width: booruCount.visible ? booruCount.x + booruCount.implicitWidth : 18
            height: 18
            Accessible.role: Accessible.StaticText
            Accessible.name: names

            // A dark rim instead of a shadow: the icon stays readable on a light image.
            Rectangle { x: -1; y: -1; width: 20; height: 20; radius: 6; color: "#73000000" }
            Item {
                width: 18; height: 18
                layer.enabled: true
                layer.smooth: true
                layer.textureSize: Qt.size(Math.ceil(18 * root._dpr), Math.ceil(18 * root._dpr))
                layer.effect: MultiEffect {
                    maskEnabled: true
                    maskSource: booruMask
                    maskThresholdMin: 0.5
                    maskSpreadAtMin: 1.0
                }
                BooruIcon {
                    size: 18
                    name: booruBadge.first ? booruBadge.first.name : ""
                    icon: booruBadge.first ? booruBadge.first.icon : ""
                }
            }
            Rectangle {
                id: booruMask
                width: 18; height: 18; radius: 5
                visible: false
                layer.enabled: true
                layer.smooth: true
            }
            Text {
                id: booruCount
                objectName: "booruCount"
                visible: root.boorus.length > 1
                x: 23
                anchors.verticalCenter: parent.verticalCenter
                textFormat: Text.PlainText
                text: "+" + (root.boorus.length - 1)
                color: "white"
                style: Text.Outline
                styleColor: "#99000000"
                font.pixelSize: 12
                font.weight: Font.DemiBold
                font.family: Theme.fontFamily
            }
            HoverHandler { id: booruHover }
            Loader {
                active: booruHover.hovered
                sourceComponent: PbToolTip { text: booruBadge.names; visible: true }
            }
        }
    }

    // Video: a play button on dark glass in the middle, readable on white thumbnails too. Not on
    // a blurred tile, whose reveal eye sits there.
    Loader {
        anchors.centerIn: parent
        active: root.kind === "film" && !root.blurred && !root.broken
        sourceComponent: Rectangle {
            width: Math.round(Math.min(40, root.width * 0.3)); height: width; radius: width / 2
            color: "#b310131c"
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("Video")
            Icon {
                anchors.centerIn: parent
                anchors.horizontalCenterOffset: 1   // a triangle looks centered a little right of center
                name: "play"
                size: Math.round(parent.width * 0.4)
                color: "white"
            }
        }
    }

    // Animated image badge (bottom-left): on the same dark glass square as the last-viewed eye.
    Loader {
        x: 7; y: parent.height - height - 7
        active: root.kind === "animate" && !root.broken
        sourceComponent: Rectangle {
            width: 24; height: 24; radius: 8
            color: "#b310131c"
            Accessible.role: Accessible.StaticText
            Accessible.name: qsTr("Animated")
            Icon { anchors.centerIn: parent; name: "animate"; size: 14; color: "white" }
        }
    }

    // State badges on the image (bottom-right): reviewed frontier, last viewed.
    Loader {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 7
        active: (root.frontier || root.lastViewed) && !root.broken
        sourceComponent: Row {
            spacing: 5
            Rectangle {
                visible: root.frontier
                height: 24; radius: 8
                width: Math.min(frontierText.implicitWidth + 16, root.width - 14 - (root.lastViewed ? 29 : 0))
                color: "#b310131c"
                Text {
                    id: frontierText
                    anchors.centerIn: parent
                    width: Math.min(implicitWidth, parent.width - 16)
                    elide: Text.ElideRight
                    text: qsTr("Reviewed up to here")
                    color: "#e2b84a"
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    font.family: Theme.fontFamily
                }
            }
            Rectangle {
                visible: root.lastViewed
                width: 24; height: 24; radius: 8
                color: "#b310131c"
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("Last viewed")
                Icon { anchors.centerIn: parent; name: "eye"; size: 14; color: "white" }
            }
        }
    }

    // Hover / focus actions: book-image, then heart (UI Decisions section 5). Shown instantly on
    // hover, 29 px rounded squares on a dark glass fill. Each stays visible while its state is on
    // (in the armed album, a favorite); fading instead of hiding keeps the slots in place.
    component TileAction: Rectangle {
        id: action
        property string iconName
        property color iconColor: "white"
        property color fill: "#9c10131c"
        property color hoverFill: "#d9292e3b"
        property bool kept: false
        signal activated()
        width: 29; height: 29; radius: 9
        opacity: root.actionsShown || kept ? 1 : 0
        enabled: opacity > 0
        activeFocusOnTab: true
        color: actionArea.containsMouse ? action.hoverFill : action.fill
        Accessible.role: Accessible.Button
        Accessible.onPressAction: action.activated()
        Icon { anchors.centerIn: parent; name: action.iconName; size: 16; color: action.iconColor }
        MouseArea {
            id: actionArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: action.activated()
        }
        Keys.onReturnPressed: action.activated()
        Keys.onSpacePressed: action.activated()
        FocusRing { baseRadius: 9; shown: action.activeFocus }
    }
    Row {
        id: actions
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 7
        spacing: 5
        visible: !root.broken

        TileAction {
            id: albumButton
            iconName: "book-image"
            fill: root.inTarget ? "#79c496" : "#9c10131c"
            hoverFill: root.inTarget ? "#79c496" : "#d9292e3b"
            iconColor: root.inTarget ? "#10261a" : "white"
            kept: root.inTarget
            Accessible.name: root.targetName ? qsTr("Toggle in %1").arg(root.targetName) : qsTr("Add to album")
            onActivated: root.albumClicked(albumButton)
        }
        TileAction {
            id: heartButton
            iconName: root.heartFilled ? "heart-fill" : "heart"
            iconColor: root.heartFilled ? Theme.red : "white"
            kept: root.favorite
            Accessible.name: root.heartFilled ? qsTr("Unfavorite") : qsTr("Favorite")
            onActivated: root.heartClicked()
        }
    }

    // Failed twice: retry button (bottom-right) on this tile only.
    Loader {
        x: parent.width - width - 8; y: parent.height - height - 8
        active: root.broken
        sourceComponent: Rectangle {
            objectName: "retryThumbnail"
            width: 36; height: 36; radius: 9
            color: retryArea.containsMouse ? "#d9292e3b" : "#9c10131c"
            Accessible.role: Accessible.Button
            Accessible.onPressAction: { root._retries = 0; root._nonce += 1; root.broken = false; }
            Accessible.name: qsTr("Retry thumbnail")
            Icon { anchors.centerIn: parent; name: "image"; size: 16; color: "white" }
            MouseArea {
                id: retryArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    root._retries = 0;
                    root._nonce += 1;
                    root.broken = false;
                }
            }
        }
    }

    Keys.onReturnPressed: root.clicked({ shift: false, ctrl: false, meta: false })
    Keys.onSpacePressed: root.clicked({ shift: false, ctrl: false, meta: false })
    FocusRing { baseRadius: Theme.tileRadius; shown: root.activeFocus && root.visualFocusHint }
    property bool visualFocusHint: false
}
