import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Floating surface anchored to an item (left-aligned with it, below, flipped above when short of
// room) or placed at a point (below/right, flipped per axis). Closes on outside press and Escape;
// Escape returns focus to the opener. Put exactly one child in it (e.g. a ColumnLayout).
// While it is open the page behind does not scroll: wheel and touchpad scrolling outside it is
// swallowed (lists inside it still scroll).
//
//   Popover { id: pop }                       Button { onClicked: pop.toggle(this) }
//
// toggle() makes a second click on the opener close the popover instead of reopening it, and
// clicking another opener replaces it (the outside press closes this one first).
Popup {
    id: root

    default property alias content: holder.data
    property Item anchor: null          // item the popover is aligned to
    property Item opener: null          // gets focus back on Escape (defaults to anchor)
    property real gap: 6
    property real edgeMargin: 12
    property bool arrow: false          // small pointer toward the anchor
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

    parent: Overlay.overlay
    modal: sheet
    focus: true
    padding: Theme.popupPadding
    topPadding: sheet ? padding + sheetHandle.height : padding
    bottomPadding: sheet && _keyboard === 0 && parent ? padding + parent.SafeArea.margins.bottom : padding // overlay's: own would loop
    width: sheet ? ow : implicitWidth
    height: sheet ? Math.min(implicitHeight, oh * 0.85 - _keyboard) : implicitHeight
    Overlay.modal: Rectangle { color: Theme.scrim }
    // An invisible layer under the popover that takes the wheel. Presses pass through it, so an
    // outside press still closes the popover and reaches what is under it.
    dim: true
    Overlay.modeless: Item {
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            onWheel: wheel => wheel.accepted = true
        }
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
            return oh - height - _keyboard + sheetHandle.offset;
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

    // Android Back closes it (Escape already does through Keys).
    onOpened: if (Shell.compact) Layers.push(root, () => root.closeExplicit())

    onClosed: {
        Layers.remove(root);
        closedAt = Date.now();
        closedByOutside = !_explicit;
        _explicit = false;
    }

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.popoverMs; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: Theme.popoverMs; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Theme.popoverMs * 0.6 }
    }

    background: PopupSurface {
        id: surface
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
