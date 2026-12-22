import QtQuick
import Panbooru

// How far something is there, `value`: 1 while `on`, else 0. A change of `on` runs there in 260 ms
// from wherever it is, or at once while `instant` and under reduced motion. Bind every size that
// changes to `value`, so they move together and end exactly at the resting layout.
QtObject {
    id: root

    property bool on: false
    property bool instant: false
    readonly property real value: _value
    property real _value: 0
    property bool _ready: false

    function _settle() {
        run.stop();
        _value = on ? 1 : 0;
    }

    onOnChanged: {
        if (!_ready)
            return;
        if (instant || Motion.reduced) {
            _settle();
            return;
        }
        run.stop();
        run.to = on ? 1 : 0;
        run.duration = Motion.ms(260);
        run.start();
    }
    onInstantChanged: if (_ready && instant) _settle()
    Component.onCompleted: {
        _ready = true;
        _settle();
    }

    readonly property NumberAnimation _run: NumberAnimation {
        id: run
        target: root
        property: "_value"
        easing.type: Easing.OutQuint
    }
}
