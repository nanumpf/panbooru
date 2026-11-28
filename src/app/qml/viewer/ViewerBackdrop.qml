import QtQuick
import QtQuick.Effects
import Panbooru

// Low-resolution derivative of the current image, blurred and dimmed; crossfades on change.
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
        anchors.fill: parent
        layer.enabled: true
        layer.effect: MultiEffect {
            blurEnabled: true
            blur: 1.0
            blurMax: 48
            brightness: -0.45
            saturation: -0.1
        }
        component Layer: Image {
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            sourceSize: Qt.size(160, 160)
            asynchronous: true
            opacity: root.front === this ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: 600 } }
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
}
