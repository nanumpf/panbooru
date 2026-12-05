import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Task bar (UI Decisions section 13): meter and caption; click opens the popover with per-task
// progress and actions. Pure: state comes from its properties, actions go to `handler` (see
// TaskList), so TaskStrip binds it to Library and the dev gallery feeds it simulated snapshots.
Item {
    id: root

    property var t: ({})                // TaskLogic.update() result
    property string tone: "running"     // running | failed | done
    property var finished: []
    property var handler: null
    readonly property alias popover: pop

    function openPopover() {
        pop.toggle(trigger);
        if (root.handler && root.handler.refreshJobs) root.handler.refreshJobs();
    }

    implicitHeight: trigger.implicitHeight + 10

    Item {
        id: trigger
        x: 5
        y: 10
        width: parent.width - 10
        readonly property bool done: root.tone === "done"
        readonly property string failedText: done ? "" : (root.t.captionFailed || "")
        readonly property string fullEndText: done ? "" : (root.t.captionEnd || "")
        // A count or percent is dropped when the caption would not fit beside it: the meter
        // already shows progress and the popover has the numbers. "Paused" always stays.
        readonly property bool endFits: !root.t.captionEndIsProgress
            || caption.implicitWidth + (failedLabel.visible ? failedLabel.implicitWidth + 8 : 0)
               + endMetrics.advanceWidth + 8 <= width
        readonly property string endText: endFits ? fullEndText : ""
        readonly property color textColor: hover.hovered || pop.visible ? "#d5dae4" : "#a5a9b4"

        implicitHeight: 4 + 6 + caption.implicitHeight
        height: implicitHeight
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.onPressAction: root.openPopover()
        Accessible.name: qsTr("Background tasks: %1").arg(
            [caption.text, trigger.endText, trigger.failedText].filter(s => s !== "").join(", "))
        Keys.onReturnPressed: pop.toggle(trigger)
        Keys.onSpacePressed: pop.toggle(trigger)

        TaskMeter {
            id: meter
            width: parent.width
            percent: root.t.percent !== undefined ? root.t.percent : 0
            indeterminate: root.tone !== "done" && !!root.t.indeterminate
            tone: root.tone
        }
        RowLayout {
            y: 10
            width: parent.width
            spacing: 8
            Text {
                id: caption
                Layout.fillWidth: true
                text: trigger.done ? qsTr("All tasks finished") : (root.t.caption || qsTr("Background tasks"))
                color: root.tone === "failed" ? Theme.red : trigger.textColor
                font.pixelSize: 11
                font.features: { "tnum": 1 }
                elide: Text.ElideRight
            }
            Text {
                id: failedLabel
                visible: trigger.failedText !== ""
                text: trigger.failedText
                color: Theme.red
                font.pixelSize: 11
                font.features: { "tnum": 1 }
            }
            Text {
                visible: trigger.endText !== ""
                text: trigger.endText
                color: trigger.textColor
                opacity: 0.75
                font.pixelSize: 11
                font.features: { "tnum": 1 }
            }
        }
        TextMetrics {
            id: endMetrics
            text: trigger.fullEndText
            font.pixelSize: 11
            font.features: { "tnum": 1 }
        }
        FocusRing { shown: trigger.activeFocus; baseRadius: 4 }
        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.openPopover() }
    }

    Popover {
        id: pop
        padding: 6
        onOpened: Layers.push(pop, function () { pop.closeExplicit(); })
        onClosed: Layers.remove(pop)

        TaskList {
            width: Math.min(320, (Overlay.overlay ? Overlay.overlay.width : 340) - 20)
            t: root.t
            finished: root.finished
            handler: root.handler
        }
    }
}
