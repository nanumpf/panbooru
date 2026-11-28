import QtQuick
import Panbooru

// 4px meter of the task bar. percent < 0 with indeterminate slides a segment.
Rectangle {
    id: root
    property real percent: 0
    property bool indeterminate: false
    property string tone: "running"     // running | paused | failed | done
    readonly property color fill: tone === "failed" ? "#e07a86" : tone === "done" ? "#86ba96"
                                  : tone === "paused" ? "#7c8699" : "#9cb5dd"
    height: 4
    radius: 3
    color: "#292f3c"
    clip: true
    Accessible.role: Accessible.ProgressBar

    Rectangle {
        id: bar
        visible: !root.indeterminate
        height: parent.height
        radius: 3
        width: parent.width * (root.tone === "done" ? 100 : Math.max(0, Math.min(100, root.percent))) / 100
        color: root.fill
        Behavior on width { NumberAnimation { duration: 400; easing.type: Easing.OutCubic } }
        Behavior on color { ColorAnimation { duration: 200 } }
    }
    Rectangle {
        id: seg
        visible: root.indeterminate
        width: parent.width * 0.4
        height: parent.height
        radius: 3
        color: root.fill
        SequentialAnimation on x {
            running: root.indeterminate && root.visible
            loops: Animation.Infinite
            NumberAnimation { from: -seg.width * 1.3; to: root.width * 1.3; duration: 1100; easing.type: Easing.InOutQuad }
        }
    }
}
