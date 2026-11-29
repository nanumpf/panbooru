import QtQuick
import QtQuick.Effects
import Panbooru

// The current post's gallery thumb, blurred, desaturated and darkened behind the artwork; it
// crossfades on navigation. Mirrors the web client's `.backdrop`: blur(46px) brightness(0.23)
// saturate(0.7) at 1.08x overscan, 800 ms ease-in-out crossfade.
Item {
    id: root
    property url source
    property Item front: a
    property Item pending: null

    onSourceChanged: {
        if (source.toString() === "")
            return;
        const next = front === a ? b : a;
        next.source = source;
        pending = next;
    }

    Item {
        id: field
        anchors.centerIn: parent
        width: (parent.width + 110) * 1.08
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
                NumberAnimation { duration: 800; easing.type: Easing.BezierSpline; easing.bezierCurve: [0.37, 0, 0.63, 1, 1, 1] }
            }
            onStatusChanged: {
                if (status === Image.Ready && root.pending === this) {
                    root.front = this;
                    root.pending = null;
                }
            }
        }
        Layer { id: a }
        Layer { id: b }
    }
    // brightness(0.23): multiply by 0.23 == black at 77 % over the field.
    Rectangle { anchors.fill: parent; color: "black"; opacity: 0.77 }
}
