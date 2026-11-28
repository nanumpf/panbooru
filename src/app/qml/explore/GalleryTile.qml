import QtQuick
import QtQuick.Shapes
import Panbooru

// One gallery thumbnail: squircle image, outline rings (favorite, selected, last viewed), hover
// actions (album, heart), media-type badge, selection badge and the failed-thumbnail retry.
// Dumb on purpose: Gallery decides what every gesture means and reacts to the signals.
//
// Retry policy (UI Decisions section 3): a failed thumbnail is retried once after 1 s; if that
// fails too, a retry icon replaces the image so the rest of the gallery stays usable.
Item {
    id: root

    required property var post
    property bool favorite: false          // red outline (suppressed in Favorites by the gallery)
    property bool heartFilled: favorite
    property bool selected: false
    property bool selecting: false
    property bool lastViewed: false
    property bool inTarget: false          // in the view's armed album
    property string targetName: ""
    property bool library: false
    property bool dragEnabled: true

    signal clicked(var modifiers)
    signal albumClicked(Item anchor)
    signal heartClicked()
    signal menuRequested(real x, real y)
    signal dragStarted()
    signal hoverStarted()

    readonly property bool hovered: hover.hovered
    readonly property bool actionsShown: hover.hovered || activeFocus || albumButton.activeFocus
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

    readonly property real _dpr: Screen.devicePixelRatio
    // Quantized so a relayout that changes tile sizes a little still hits the decode cache.
    readonly property int _decodeW: Math.max(64, Math.ceil(width * _dpr * 1.15 / 64) * 64)
    readonly property int _decodeH: Math.max(64, Math.ceil(height * _dpr * 1.15 / 64) * 64)

    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: (post.tags || []).slice(0, 8).join(" ")
    Accessible.onPressAction: root.clicked({ shift: false, ctrl: false, meta: false })

    HoverHandler {
        id: hover
        onHoveredChanged: if (hovered) root.hoverStarted()
    }

    SquircleImage {
        id: image
        anchors.fill: parent
        source: root.broken ? "" : Api.image(MediaLogic.mediaBaseFor(root.post, root.library)
                                              + "?recipe=thumb"
                                              + (root._nonce > 0 ? "&retry=" + root._nonce : ""))
        sourceSize: Qt.size(root._decodeW, root._decodeH)
        onStatusChanged: {
            if (status !== Image.Error)
                return;
            if (root._retries === 0) {
                root._retries = 1;
                retryTimer.start();
            } else {
                root.broken = true;
            }
        }
    }

    Timer {
        id: retryTimer
        interval: 1000
        onTriggered: root._nonce += 1
    }

    // Outline rings, outermost first (UI Decisions section 23: inset, follow the squircle).
    Loader {
        anchors.fill: parent
        active: root.favorite || root.selected || root.lastViewed
        // A ShapePath only renders as a direct child of a Shape, so each ring is its own Shape.
        sourceComponent: Item {
            id: rings
            readonly property var list: {
                const outlines = [];
                if (root.lastViewed)
                    outlines.push({ key: "last-viewed", color: "#e2b84a", label: qsTr("Last viewed") });
                if (root.favorite)
                    outlines.push({ key: "favorite", color: "#d86d7d" });
                if (root.selected)
                    outlines.push({ key: "selected", color: "#bfd3f5" });
                return MediaLogic.outlineRings(root.width, root.height, outlines);
            }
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

    // "Last viewed" label next to the ring.
    Rectangle {
        visible: root.lastViewed
        x: 9; y: parent.height - height - 9
        radius: 9
        color: "#cc12151b"
        width: lastText.implicitWidth + 16
        height: 20
        Text {
            id: lastText
            anchors.centerIn: parent
            text: qsTr("Last viewed")
            color: "#e2b84a"
            font.pixelSize: 11
            font.weight: Font.DemiBold
            font.family: Theme.fontFamily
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
    }

    DragHandler {
        id: dragHandler
        target: null
        enabled: root.dragEnabled && !root.broken
        acceptedButtons: Qt.LeftButton
        onActiveChanged: if (active) root.dragStarted()
    }

    // Selection badge (top-left).
    Rectangle {
        visible: root.selected
        x: 9; y: 9
        width: 20; height: 20; radius: 10
        color: "#bfd3f5"
        Icon {
            anchors.centerIn: parent
            name: "check"
            size: 12
            color: "#172238"
        }
    }

    // Media type badge (bottom-left; a "Last viewed" label would overlap, so it moves up).
    Rectangle {
        visible: root.kind !== ""
        x: 9; y: parent.height - height - 9 - (root.lastViewed ? 26 : 0)
        width: 24; height: 24; radius: 12
        color: "#a6101216"
        Icon {
            anchors.centerIn: parent
            name: root.kind
            size: 14
            color: "#e9edf5"
        }
    }

    // In the armed album.
    Rectangle {
        visible: root.inTarget
        x: parent.width - width - 9; y: parent.height - height - 9
        width: 22; height: 22; radius: 11
        color: Theme.green
        Icon { anchors.centerIn: parent; name: "check"; size: 13; color: "#10281a" }
    }

    // Hover / focus actions: book-image, then heart (UI Decisions section 5).
    Row {
        id: actions
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 9
        spacing: 6
        opacity: root.actionsShown && !root.broken ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.hoverMs } }

        Rectangle {
            id: albumButton
            width: 30; height: 30; radius: 15
            activeFocusOnTab: true
            color: albumArea.pressed ? "#e61a1e26" : albumArea.containsMouse ? "#e6303848" : "#cc12151b"
            border.width: root.inTarget ? 1 : 0
            border.color: Theme.green
            Accessible.role: Accessible.Button
            Accessible.name: root.targetName ? qsTr("Toggle in %1").arg(root.targetName) : qsTr("Add to album")
            Accessible.onPressAction: root.albumClicked(albumButton)
            Icon { anchors.centerIn: parent; name: "book-image"; size: 16
                   color: root.inTarget ? Theme.green : "#eef0f5" }
            MouseArea {
                id: albumArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.albumClicked(albumButton)
            }
            Keys.onReturnPressed: root.albumClicked(albumButton)
            Keys.onSpacePressed: root.albumClicked(albumButton)
            FocusRing { baseRadius: 15; shown: albumButton.activeFocus }
        }
        Rectangle {
            id: heartButton
            width: 30; height: 30; radius: 15
            activeFocusOnTab: true
            color: heartArea.pressed ? "#e61a1e26" : heartArea.containsMouse ? "#e6303848" : "#cc12151b"
            Accessible.role: Accessible.Button
            Accessible.name: root.heartFilled ? qsTr("Unfavorite") : qsTr("Favorite")
            Accessible.onPressAction: root.heartClicked()
            Icon { anchors.centerIn: parent
                   name: root.heartFilled ? "heart-fill" : "heart"; size: 16
                   color: root.heartFilled ? Theme.red : "#eef0f5" }
            MouseArea {
                id: heartArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.heartClicked()
            }
            Keys.onReturnPressed: root.heartClicked()
            Keys.onSpacePressed: root.heartClicked()
            FocusRing { baseRadius: 15; shown: heartButton.activeFocus }
        }
    }

    // Failed twice: retry icon on this tile only.
    Rectangle {
        visible: root.broken
        anchors.centerIn: parent
        width: 44; height: 44; radius: 22
        color: retryArea.containsMouse ? "#e6303848" : "#cc12151b"
        Accessible.role: Accessible.Button
        Accessible.onPressAction: { root._retries = 0; root._nonce += 1; root.broken = false; }
        Accessible.name: qsTr("Retry thumbnail")
        Icon { anchors.centerIn: parent; name: "retry"; size: 20; color: "#eef0f5" }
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

    Keys.onReturnPressed: root.clicked({ shift: false, ctrl: false, meta: false })
    Keys.onSpacePressed: root.clicked({ shift: false, ctrl: false, meta: false })
    FocusRing { baseRadius: Theme.squircleRadius; shown: root.activeFocus && root.visualFocusHint }
    property bool visualFocusHint: false
}
