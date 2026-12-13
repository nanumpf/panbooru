import QtQuick
import QtQuick.Effects
import Panbooru

// The current post's gallery thumb, blurred, desaturated and darkened behind the artwork; it
// crossfades on navigation. Mirrors the web client's `.backdrop`: blur(46px) brightness(0.23)
// saturate(0.7) at 1.08x overscan, 800 ms ease-in-out crossfade. Like the stage image, a thumb that
// is ready within quickLoadMs (a cache hit) swaps in at once instead of crossfading.
Item {
    id: root
    property url source
    property Item front: a
    property Item pending: null
    property int quickLoadMs: 120
    property double attachedAt: 0
    property bool crossfade: true
    /// Moves the blurred picture sideways inside the item (parallax during a swipe); `overscan`
    /// widens it on both sides so a shift up to that far never shows its edge. Clip the item.
    property real shift: 0
    property real overscan: 0

    function show(layer) {
        crossfade = Date.now() - attachedAt >= quickLoadMs;
        front = layer;
        pending = null;
    }

    onSourceChanged: {
        if (source.toString() === "")
            return;
        const next = front === a ? b : a;
        attachedAt = Date.now();
        pending = next;
        next.source = source;
        if (next.status === Image.Ready && pending === next)
            show(next);
    }

    Item {
        id: field
        anchors.centerIn: parent
        anchors.horizontalCenterOffset: root.shift
        width: (parent.width + 2 * root.overscan + 110) * 1.08
        height: (parent.height + 110) * 1.08
        layer.enabled: true
        layer.effect: MultiEffect {
            blurEnabled: true
            blur: 1.0
            blurMax: 48
            saturation: -0.3
        }
        component Layer: Image {
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            sourceSize: Qt.size(160, 160)
            asynchronous: true
            opacity: root.front === this ? 1 : 0
            Behavior on opacity {
                enabled: root.crossfade
                NumberAnimation { duration: 800; easing.type: Easing.BezierSpline; easing.bezierCurve: [0.37, 0, 0.63, 1, 1, 1] }
            }
            onStatusChanged: {
                if (status === Image.Ready && root.pending === this)
                    root.show(this);
            }
        }
        Layer { id: a }
        Layer { id: b }
    }
    // brightness(0.23): multiply by 0.23 == black at 77 % over the field. All of the field, not
    // just this item: an unclipped backdrop's overscan shows too (the swipe neighbor's in the gap).
    Rectangle { anchors.fill: field; color: "black"; opacity: 0.77 }
}
