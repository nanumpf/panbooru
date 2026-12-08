import QtQuick

// Touch scrolling for a Flickable / ListView, in place of the view's own dragging. Lay it over
// the view and turn the view's dragging off where it is enabled:
//
//   ListView { id: list; interactive: !scroller.enabled }
//   TouchScroller { id: scroller; flickable: list; anchors.fill: list }
//
// A Flickable whose press lands on a child (a tile's MouseArea) needs one move past the drag
// threshold to take the touch from the child and a second to start dragging, and it counts the
// drag from that second move: a fast swipe loses its first 100-200 px and the list seems not to
// react. This follows the finger from where it went down. Its handlers only take passive grabs
// until the finger moves, so taps and long-presses still reach the items below.
//
// A touch that stops a fling must not also tap what is under it: views check stoppedFling
// before acting on a tap. Flinging again in the same direction while a fling runs adds the
// remaining speed, like Android's lists.
Item {
    id: root

    required property Flickable flickable
    // True from a press that stopped a fling until just after its release.
    readonly property bool stoppedFling: _stopped
    // Below this release speed (px/s) the list stops where the finger left it.
    property real minimumFlickVelocity: 150

    property bool _stopped: false
    property real _carried: 0
    property real _startY: 0 // contentY when the finger went down

    function _clamp(y) {
        const f = flickable;
        const top = f.originY - f.topMargin;
        const bottom = f.originY + f.contentHeight + f.bottomMargin - f.height;
        return Math.max(top, Math.min(Math.max(top, bottom), y));
    }

    // From the press, not from where the drag threshold was crossed (DragHandler's translation).
    function _follow() {
        const c = drag.centroid;
        flickable.contentY = _clamp(_startY - (c.scenePosition.y - c.scenePressPosition.y));
    }

    PointHandler {
        id: touch
        enabled: root.enabled
        onActiveChanged: {
            const f = root.flickable;
            if (active) {
                root._stopped = f.moving;
                root._carried = f.moving ? f.verticalVelocity : 0;
                if (f.moving)
                    f.cancelFlick();
                root._startY = f.contentY;
            } else {
                // The item under the finger gets its release (and click) after this handler.
                Qt.callLater(() => root._stopped = false);
            }
        }
    }

    DragHandler {
        id: drag
        enabled: root.enabled
        target: null
        xAxis.enabled: false
        onActiveChanged: {
            const f = root.flickable;
            if (active) {
                root._follow();
                return;
            }
            // Finger down = positive velocity = content towards its start (contentY falls).
            let v = centroid.velocity.y;
            // verticalVelocity is positive while contentY grows: the opposite sign.
            if (root._carried !== 0 && Math.sign(-root._carried) === Math.sign(v))
                v -= root._carried;
            root._carried = 0;
            if (Math.abs(v) >= root.minimumFlickVelocity)
                f.flick(0, v);
        }
        onCentroidChanged: if (active) root._follow()
    }
}
