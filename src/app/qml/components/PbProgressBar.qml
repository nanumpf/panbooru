import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Thin progress bar. `value` 0..1 is determinate; `indeterminate: true` slides a segment.
ProgressBar {
    id: root

    from: 0
    to: 1
    implicitWidth: 200
    implicitHeight: 4
    Accessible.name: qsTr("Progress")

    background: Rectangle {
        radius: height / 2
        color: Theme.trackBg
    }

    contentItem: Item {
        clip: true

        Rectangle {
            visible: !root.indeterminate
            width: root.visualPosition * parent.width
            height: parent.height
            radius: height / 2
            color: Theme.accent
            Behavior on width { NumberAnimation { duration: Theme.hoverMs * 2; easing.type: Easing.OutCubic } }
        }

        Rectangle {
            id: segment
            visible: root.indeterminate
            width: parent.width * 0.35
            height: parent.height
            radius: height / 2
            color: Theme.accent
            SequentialAnimation on x {
                running: root.indeterminate && root.visible
                loops: Animation.Infinite
                NumberAnimation { from: -segment.width; to: root.width; duration: 1200; easing.type: Easing.InOutQuad }
            }
        }
    }
}
