import QtQuick

// Wheel scrolling for a Flickable / ListView / GridView. Declare it inside the view:
//
//   ListView { id: list; WheelScroller { flickable: list } }
//
// Qt Quick turns a notched mouse wheel (angleDelta only, the usual case on Linux) into a short
// flick, so each notch moves only a few pixels and a high flickDeceleration makes it worse. This
// moves the view a fixed distance per notch instead, using the desktop's "lines per notch"
// setting (KDE: Mouse > Scroll speed), with a short ease. Touchpads keep Qt's own kinetic
// scrolling; pixel deltas from other devices (Magic Mouse) are applied as given.
WheelHandler {
    id: root

    required property Flickable flickable
    // Pixels per wheel line; one notch is Qt.styleHints.wheelScrollLines lines (default 3).
    property real lineHeight: 40

    acceptedDevices: PointerDevice.Mouse
    acceptedModifiers: Qt.NoModifier
    target: null

    property real _goal: 0

    function _clamp(y) {
        const f = flickable;
        const top = f.originY - f.topMargin;
        const bottom = f.originY + f.contentHeight + f.bottomMargin - f.height;
        return Math.max(top, Math.min(Math.max(top, bottom), y));
    }

    onWheel: event => {
        const f = flickable;
        if (!f || !f.interactive)
            return;
        f.cancelFlick();
        if (event.pixelDelta.y !== 0) {
            anim.stop();
            f.contentY = _clamp(f.contentY - event.pixelDelta.y);
            return;
        }
        if (event.angleDelta.y === 0)
            return;
        const lines = Math.max(1, Qt.styleHints.wheelScrollLines || 3);
        const from = anim.running ? _goal : f.contentY;
        _goal = _clamp(from - event.angleDelta.y / 120 * lines * lineHeight);
        anim.stop();
        anim.to = _goal;
        anim.start();
    }

    property NumberAnimation _anim: NumberAnimation {
        id: anim
        target: root.flickable
        property: "contentY"
        duration: 140
        easing.type: Easing.OutCubic
    }
}
