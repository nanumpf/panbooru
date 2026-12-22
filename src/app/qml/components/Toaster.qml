import QtQuick
import Panbooru

// Renders `Toasts`. Place once, filling the window, above everything else (z high).
// Floating toasts stack at the bottom centre, or centred on `followItem` (the gallery grid) a
// little above its bottom edge. Anchored toasts sit left of their anchor rectangle and slide in
// from the right.
Item {
    id: root

    property Item followItem: null
    property real bottomOffset: 64
    property bool reducedMotion: false

    anchors.fill: parent
    z: 1000

    // Never intercept pointer events outside the pills.
    ListView {
        id: stack
        interactive: false
        model: Toasts.floating
        spacing: 8
        width: 640
        height: contentHeight
        verticalLayoutDirection: ListView.BottomToTop
        x: {
            const f = root.followItem;
            const cx = f ? f.mapToItem(root, f.width / 2, 0).x : root.width / 2;
            return cx - width / 2;
        }
        y: {
            const f = root.followItem;
            const bottom = f ? f.mapToItem(root, 0, f.height).y : root.height;
            return bottom - root.bottomOffset - height;
        }

        delegate: Item {
            id: cell
            width: ListView.view.width
            height: pill.height
            ToastPill {
                id: pill
                anchors.horizontalCenter: parent.horizontalCenter
                maxWidth: Shell.compact ? root.width - 24 : Infinity
                tid: cell.tid
                message: cell.message
                tone: cell.tone
                actionLabel: cell.actionLabel
            }
            required property string tid
            required property string message
            required property string tone
            required property string actionLabel
        }

        add: Transition {
            ParallelAnimation {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: root.reducedMotion ? 0 : Theme.toastSlideMs }
                NumberAnimation { property: "y"; from: stack.height + 28; duration: root.reducedMotion ? 0 : Theme.toastSlideMs; easing.type: Easing.OutCubic }
            }
        }
        remove: Transition {
            NumberAnimation { property: "opacity"; to: 0; duration: root.reducedMotion ? 0 : Theme.toastSlideMs }
        }
        displaced: Transition {
            NumberAnimation { properties: "y"; duration: Theme.toastSlideMs; easing.type: Easing.OutCubic }
        }
    }

    Repeater {
        model: Toasts.anchored
        delegate: ToastPill {
            id: anchoredPill
            maxWidth: Shell.compact ? root.width - 24 : Infinity
            required property int index
            required property real anchorLeft
            required property real anchorTop
            required property real anchorHeight
            x: Math.max(12, anchorLeft - width - 14) + slide
            y: Math.max(12, Math.min(root.height - height - 12, anchorTop + (anchorHeight - height) / 2))
            property real slide: 48
            opacity: 0
            Component.onCompleted: enterAnim.start()
            ParallelAnimation {
                id: enterAnim
                NumberAnimation { target: anchoredPill; property: "slide"; to: 0; duration: root.reducedMotion ? 0 : Theme.toastSlideMs; easing.type: Easing.OutCubic }
                NumberAnimation { target: anchoredPill; property: "opacity"; to: 1; duration: root.reducedMotion ? 0 : Theme.toastSlideMs }
            }
        }
    }
}
