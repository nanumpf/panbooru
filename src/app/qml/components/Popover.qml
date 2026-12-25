import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Floating surface anchored to an item (left-aligned with it, below, flipped above when short of
// room) or placed at a point (below/right, flipped per axis). Closes on outside press and Escape;
// Escape returns focus to the opener. Put exactly one child in it (e.g. a ColumnLayout).
// While it is open the page behind is inert: it does not scroll (lists inside the popover still
// do), shows no hover effects, and the outside press that closes the popover is swallowed.
//
//   Popover { id: pop }                       Button { onClicked: pop.toggle(this) }
//
// toggle() makes a second click on the opener close the popover instead of reopening it.
// `lively`: it grows from the corner next to its anchor, and shrinks a little as it goes.
Popup {
    id: root

    default property alias content: holder.data
    property Item anchor: null          // item the popover is aligned to
    property Item opener: null          // gets focus back on Escape (defaults to anchor)
    property real gap: 6
    property real edgeMargin: 12
    property bool arrow: false          // small pointer toward the anchor
    property bool lively: false
    property alias surface: surface

    // Anchor rectangle or cursor point in overlay coordinates, captured when opened.
    property real ax: 0
    property real ay: 0
    property real aw: 0
    property real ah: 0
    property bool pointMode: false
    property double closedAt: 0
    property bool closedByOutside: false

    // Phone layout: a popover wider than the window minus 32 opens as a bottom sheet instead
    // (full width, scrim, grab handle, above the keyboard). Decided when it opens.
    property bool sheet: false
    readonly property real _keyboard: sheet ? Shell.keyboardHeight : 0
    property real _slide: 1             // how far up the sheet is, 0 to 1 (as BottomSheet)

    parent: Overlay.overlay
    // Modal, so what is behind it is shielded: no hover effects or cursor shapes there, no
    // scrolling, and the outside press that closes the popover goes no further. Only the sheet
    // shows a scrim.
    modal: true
    focus: true
    padding: Theme.popupPadding
    topPadding: sheet ? padding + sheetHandle.height : padding
    bottomPadding: sheet && _keyboard === 0 && parent ? padding + parent.SafeArea.margins.bottom : padding // overlay's: own would loop
    width: sheet ? ow : implicitWidth
    height: sheet ? Math.min(implicitHeight, oh * 0.85 - _keyboard) : implicitHeight
    Overlay.modal: Rectangle {
        color: root.sheet ? Theme.scrim : "transparent"
        Behavior on opacity { SheetSlide {} }
    }
    component SheetSlide: NumberAnimation {
        duration: Motion.reduced ? 0 : 200
        easing.type: Easing.OutCubic
    }
    closePolicy: Popup.CloseOnPressOutside

    readonly property real ow: Overlay.overlay ? Overlay.overlay.width : 0
    readonly property real oh: Overlay.overlay ? Overlay.overlay.height : 0
    readonly property bool flipX: pointMode && ax + gap + width > ow - edgeMargin
    readonly property bool flipY: ay + ah + gap + height > oh - edgeMargin && ay - gap - height >= edgeMargin

    x: {
        if (sheet)
            return 0;
        let v;
        if (pointMode)
            v = flipX ? ax - width - 4 : ax + 4;
        else
            v = ax;
        return Math.max(edgeMargin, Math.min(v, ow - width - edgeMargin));
    }
    y: {
        if (sheet)
            return oh - (height + _keyboard) * _slide + sheetHandle.offset;
        let v = pointMode ? (flipY ? ay - height - 4 : ay + 4)
                          : (flipY ? ay - height - gap : ay + ah + gap);
        return Math.max(edgeMargin, Math.min(v, oh - height - edgeMargin));
    }

    function _capture(item, px, py) {
        const o = Overlay.overlay;
        if (item) {
            const p = item.mapToItem(o, px === undefined ? 0 : px, py === undefined ? 0 : py);
            ax = p.x; ay = p.y;
            aw = px === undefined ? item.width : 0;
            ah = py === undefined ? item.height : 0;
        }
        _decideSheet();
    }

    // As a sheet the child takes the sheet's width; its own width comes back when it is a
    // popover again (restored as a value).
    property var _childWidths: null
    function _decideSheet() {
        const kids = holder.children;
        if (_childWidths) {
            for (let i = 0; i < kids.length && i < _childWidths.length; ++i)
                kids[i].width = _childWidths[i];
            _childWidths = null;
        }
        sheet = Shell.compact && scope.implicitWidth + leftPadding + rightPadding > ow - 32;
        if (sheet) {
            _childWidths = [];
            for (let i = 0; i < kids.length; ++i) {
                _childWidths.push(kids[i].width);
                kids[i].width = Qt.binding(() => holder.width);
            }
        }
    }

    /** Open aligned to `item`. */
    function openFor(item) {
        anchor = item;
        if (!opener)
            opener = item;
        pointMode = false;
        _capture(item);
        open();
    }

    /** Open at (x, y) in `item` coordinates (e.g. a context-menu click). */
    function openAt(item, x, y) {
        pointMode = true;
        _capture(item, x, y);
        open();
    }

    /** Open for the item, or close if already open; ignores the click that just dismissed it. */
    function toggle(item) {
        if (opened || visible) {
            closeExplicit();
        } else if (Date.now() - closedAt > 400 || !closedByOutside) {
            openFor(item);
        }
    }

    property bool _explicit: false

    /** Close from code or a repeated opener click (not an outside press). */
    function closeExplicit() {
        _explicit = true;
        close();
    }

    // Android Back and the mouse's Back button close it (Escape already does through Keys).
    onOpened: if (layer) Layers.push(root, () => root.closeExplicit())
    /** Off for one that is not opened by the user, such as a card shown on hover. */
    property bool layer: true
    // A page that goes away with it open sends no `closed`.
    Component.onDestruction: Layers.remove(root)

    onClosed: {
        _leaving = false;
        Layers.remove(root);
        closedAt = Date.now();
        closedByOutside = !_explicit;
        _explicit = false;
    }

    // How far below its place a lively popover is while it opens. Moved by transforms: x and y stay
    // the resting place, whatever changes size meanwhile.
    property real _rise: 0
    property bool _leaving: false
    transformOrigin: {
        if (!lively)
            return Popup.Center;
        const right = ax + aw / 2 > x + width / 2;
        return flipY ? (right ? Popup.BottomRight : Popup.BottomLeft)
                     : (right ? Popup.TopRight : Popup.TopLeft);
    }
    onAboutToShow: {
        sheetHandle.offset = 0;
        if (sheet) {
            opacity = scale = 1;
            _rise = 0;
        } else if (!lively || !_leaving) {   // else opened again while it goes: on from where it is
            opacity = lively ? 0 : 1;
            scale = lively ? 0.95 : 1;
            _rise = lively ? 6 : 0;
        }
        _leaving = false;
    }
    onAboutToHide: _leaving = true

    readonly property Transition livelyEnter: Transition {
        NumberAnimation { property: "opacity"; to: 1; duration: Motion.reduced ? 0 : 220; easing.type: Easing.OutQuint }
        NumberAnimation { property: "scale"; to: 1; duration: Motion.reduced ? 0 : 220; easing.type: Easing.OutQuint }
        NumberAnimation { target: root; property: "_rise"; to: 0; duration: Motion.reduced ? 0 : 220; easing.type: Easing.OutQuint }
    }
    readonly property Transition livelyExit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Motion.reduced ? 0 : 110; easing.type: Easing.OutQuint }
        NumberAnimation { property: "scale"; to: 0.98; duration: Motion.reduced ? 0 : 110; easing.type: Easing.OutQuint }
    }

    enter: sheet ? _sheetEnter : lively ? livelyEnter : _plainEnter
    exit: sheet ? _sheetExit : lively ? livelyExit : _plainExit
    readonly property Transition _sheetEnter: Transition {
        SheetSlide { target: root; property: "_slide"; from: 0; to: 1 }
    }
    readonly property Transition _sheetExit: Transition {
        SheetSlide { target: root; property: "_slide"; to: 0 }
    }
    readonly property Transition _plainEnter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.popoverMs; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: Theme.popoverMs; easing.type: Easing.OutCubic }
        }
    }
    readonly property Transition _plainExit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Theme.popoverMs * 0.6 }
    }

    background: PopupSurface {
        id: surface
        transform: Translate { y: root._rise }
        Rectangle {
            visible: root.arrow && !root.pointMode && !root.sheet
            width: 10; height: 10; rotation: 45
            color: Theme.popupBg
            border.width: 1
            border.color: Theme.popupBorder
            x: Math.max(14, Math.min(root.ax + root.aw / 2 - root.x - 5, parent.width - 24))
            y: root.flipY ? parent.height - 6 : -4
            z: -1
        }
    }

    contentItem: FocusScope {
        id: scope
        focus: true
        transform: Translate { y: root._rise }
        implicitWidth: holder.childrenRect.width
        implicitHeight: holder.childrenRect.height

        Item {
            id: holder
            anchors.fill: parent
        }

        SheetHandle {
            id: sheetHandle
            visible: root.sheet
            height: root.sheet ? implicitHeight : 0
            y: -height - 4
            anchors.horizontalCenter: parent.horizontalCenter
            onDismissed: root.closeExplicit()
        }

        Keys.onEscapePressed: event => {
            event.accepted = true;
            const target = root.opener || root.anchor;
            root.closeExplicit();
            if (target && target.visible)
                target.forceActiveFocus(Qt.PopupFocusReason);
        }
    }
}
