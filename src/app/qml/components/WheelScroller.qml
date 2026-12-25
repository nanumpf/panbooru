import QtQuick
import Panbooru

// Wheel scrolling for a Flickable / ListView / GridView. Declare it inside the view:
//
//   ListView { id: list; WheelScroller { flickable: list } }
//
// Qt Quick turns a notched mouse wheel into a short flick, so on Linux each notch barely moves
// the view. This handles every wheel event itself, whatever device type the platform reports:
//
// - Wheel notches (angleDelta, no scroll phase): move a fixed distance per notch, using the
//   desktop's "lines per notch" setting (KDE: Mouse > Scroll speed), on a spring (SpringValue),
//   so quick notches add up into one smooth motion instead of each restarting an ease.
//   High-resolution wheels that send fractions of a notch move proportionally.
// - Phased pixel scrolling (touchpads, Magic Mouse): follow the fingers, then flick with the
//   measured velocity when the gesture ends, unless the platform sends its own momentum.
//
// Debug: QT_LOGGING_RULES="panbooru.wheel.debug=true" logs each event.
WheelHandler {
    id: root

    required property Flickable flickable
    // Pixels per wheel line; one notch is Qt.styleHints.wheelScrollLines lines (default 3).
    property real lineHeight: 40

    acceptedDevices: PointerDevice.AllDevices
    acceptedModifiers: Qt.NoModifier
    target: null

    property real _goal: 0
    property real _velocity: 0
    property real _lastTime: 0
    property bool _momentum: false

    property LoggingCategory _log: LoggingCategory {
        name: "panbooru.wheel"
        defaultLogLevel: LoggingCategory.Warning
    }

    /// Ends a running motion where it is.
    function stop() {
        anim.stop();
    }

    /// The content was given new coordinates, `dy` further on: a running motion goes on in them.
    function shift(dy) {
        _goal += dy;
        if (anim.running)
            anim.shift(dy);
    }

    function _clamp(y) {
        const f = flickable;
        const top = f.originY - f.topMargin;
        const bottom = f.originY + f.contentHeight + f.bottomMargin - f.height;
        return Math.max(top, Math.min(Math.max(top, bottom), y));
    }

    function _moveBy(dy) {
        anim.stop();
        const f = flickable;
        const before = f.contentY;
        f.contentY = _clamp(before - dy);
        const now = Date.now();
        const dt = Math.max(1, now - _lastTime);
        if (now - _lastTime < 100)
            _velocity = 0.7 * _velocity + 0.3 * (f.contentY - before) / dt * 1000;
        else
            _velocity = 0;
        _lastTime = now;
    }

    onWheel: event => {
        const f = flickable;
        const phase = event.phase === undefined ? Qt.NoScrollPhase : event.phase;
        const dev = root.point && root.point.device ? root.point.device : null;
        console.debug(_log, "wheel", "device", dev ? dev.name : "?", "type", dev ? dev.type : "?",
            "angle", event.angleDelta.x, event.angleDelta.y,
            "pixel", event.pixelDelta.x, event.pixelDelta.y, "phase", phase, "inverted", event.inverted);
        if (!f || !f.interactive)
            return;
        f.cancelFlick();

        const px = event.pixelDelta.y;
        const phased = phase !== Qt.NoScrollPhase;
        if (phased && (px !== 0 || phase === Qt.ScrollBegin || phase === Qt.ScrollEnd || phase === Qt.ScrollMomentum)) {
            if (phase === Qt.ScrollBegin) {
                _momentum = false;
                _velocity = 0;
                _lastTime = Date.now();
            } else if (phase === Qt.ScrollMomentum) {
                _momentum = true;  // the platform drives inertia (macOS)
            }
            if (px !== 0)
                _moveBy(px);
            if (phase === Qt.ScrollEnd && !_momentum && Math.abs(_velocity) > 200)
                f.flick(0, -_velocity);
            return;
        }

        const ay = event.angleDelta.y;
        if (ay === 0) {
            if (px !== 0)
                _moveBy(px);
            return;
        }
        const lines = Math.max(1, Qt.styleHints.wheelScrollLines || 3);
        // A notch during the motion moves the goal on and keeps the speed.
        if (!anim.running)
            anim.jump(f.contentY);
        const from = anim.running ? _goal : f.contentY;
        _goal = _clamp(from - ay / 120 * lines * lineHeight);
        anim.target = _goal;
    }

    function _show(value) {
        const f = flickable;
        if (!f)
            return;
        // The content may have shrunk under a running motion: stop at its end.
        const y = _clamp(value);
        f.contentY = y;
        if (y !== value)
            anim.jump(y);
    }

    property SpringValue _anim: SpringValue {
        id: anim
        tuning: SpringValue.Scroll
        onValueChanged: if (running) root._show(value)
        onSettled: root._show(value)
    }
}
