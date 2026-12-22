import QtQuick
import Panbooru

// The current order's icon in the search bar. A change of order while it is on screen is drawn by
// an OrderGlyph (none under reduced motion or while `instant`); at rest it is a plain Icon like its
// neighbours.
Item {
    id: root

    property string iconName
    property int size: 17
    property color color: Theme.text
    property bool instant: false
    property string _shown     // the icon at rest, or the one a running change leads to

    implicitWidth: size
    implicitHeight: size

    Component.onCompleted: _shown = iconName
    onIconNameChanged: {
        const from = _shown;
        if (from === "")
            return;            // still being created
        _shown = iconName;
        change.stop();
        if (!visible || instant || Motion.ms(1) === 0)
            return;
        glyph.from = from;
        glyph.to = iconName;
        change.duration = Motion.ms(glyph.duration);   // read now: a binding would not follow it
        change.start();
    }
    onInstantChanged: if (instant) change.stop()
    onVisibleChanged: if (!visible) change.stop()

    Icon {
        objectName: "orderIconRest"
        visible: !change.running
        name: root.iconName
        size: root.size
        color: root.color
    }
    OrderGlyph {
        id: glyph
        objectName: "orderIconGlyph"
        visible: change.running
        width: root.size
        height: root.size
        color: root.color
    }
    NumberAnimation {
        id: change
        target: glyph
        property: "progress"
        from: 0
        to: 1
        easing.type: Easing.Linear
    }
}
