import QtQuick
import Panbooru

// Grab handle at the top of a bottom sheet. Dragging it moves the sheet down by `offset`;
// letting go past `threshold` emits dismissed(), otherwise the sheet springs back.
Item {
    id: root

    property real offset: 0
    property real threshold: 80
    signal dismissed()

    implicitHeight: 24
    implicitWidth: 64

    Rectangle {
        anchors.centerIn: parent
        width: 36
        height: 4
        radius: 2
        color: Theme.separator
    }

    DragHandler {
        id: drag
        target: null
        xAxis.enabled: false
        onTranslationChanged: root.offset = Math.max(0, translation.y)
        onActiveChanged: {
            if (active)
                return;
            const past = root.offset > root.threshold;
            root.offset = 0;
            if (past)
                root.dismissed();
        }
    }
}
