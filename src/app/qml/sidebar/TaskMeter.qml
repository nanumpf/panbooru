import QtQuick
import Panbooru

// 4px meter of the task bar. percent < 0 with indeterminate slides a segment.
Rectangle {
    id: root
    property real percent: 0
    property bool indeterminate: false
    property string tone: "running"     // running | paused | failed | done
    readonly property color fill: tone === "failed" ? Theme.meterFailed : tone === "done" ? Theme.meterDone
                                  : tone === "paused" ? Theme.meterPaused : Theme.meterRunning
    height: 4
    radius: 3
    color: Theme.meterTrack
    clip: true
    Accessible.role: Accessible.ProgressBar
    Accessible.name: indeterminate || percent < 0 ? qsTr("In progress")
                                                  : qsTr("%1 percent").arg(Math.round(tone === "done" ? 100 : percent))

    Rectangle {
        id: bar
        visible: !root.indeterminate
        height: parent.height
        radius: 3
        width: parent.width * (root.tone === "done" ? 100 : Math.max(0, Math.min(100, root.percent))) / 100
        color: root.fill
    }
    Rectangle {
        id: seg
        visible: root.indeterminate
        width: parent.width * 0.4
        height: parent.height
        radius: 3
        color: root.fill
        // Phase from the wall clock, not from when this meter was made: the task list rebuilds
        // its cards on every update, and a fresh meter carries on where the old one was.
        x: -width * 1.3
        FrameAnimation {
            running: root.indeterminate && root.visible
            onTriggered: {
                const t = (Date.now() % 1100) / 1100;
                const eased = t < 0.5 ? 2 * t * t : 1 - Math.pow(-2 * t + 2, 2) / 2; // InOutQuad
                const from = -seg.width * 1.3;
                seg.x = from + (root.width * 1.3 - from) * eased;
            }
        }
    }
}
