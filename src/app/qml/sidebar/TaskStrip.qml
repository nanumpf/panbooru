import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Task bar at the bottom of the sidebar (UI Decisions section 13): meter and caption; click opens
// the popover with per-task progress and actions. State comes from the Library singleton.
Item {
    id: root

    readonly property var t: Library.tasks
    readonly property string tone: Library.taskTone
    implicitHeight: trigger.implicitHeight + 10

    Item {
        id: trigger
        x: 5
        y: 10
        width: parent.width - 10
        implicitHeight: 4 + 6 + caption.implicitHeight
        height: implicitHeight
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.onPressAction: { pop.toggle(trigger); Library.refreshJobs(); }
        Accessible.name: qsTr("Background tasks: %1").arg(caption.text)
        Keys.onReturnPressed: pop.toggle(trigger)
        Keys.onSpacePressed: pop.toggle(trigger)

        TaskMeter {
            id: meter
            width: parent.width
            percent: root.t.percent !== undefined ? root.t.percent : 0
            indeterminate: root.tone !== "done" && !!root.t.indeterminate
            tone: root.tone
        }
        Text {
            id: caption
            y: 10
            width: parent.width
            text: root.tone === "done" ? qsTr("All tasks finished") : (root.t.caption || qsTr("Background tasks"))
            color: root.tone === "failed" ? "#e07a86" : (hover.hovered || pop.visible ? "#d5dae4" : "#a5a9b4")
            font.pixelSize: 11
            elide: Text.ElideRight
        }
        FocusRing { shown: trigger.activeFocus; baseRadius: 4 }
        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: { pop.toggle(trigger); Library.refreshJobs(); } }
    }

    Popover {
        id: pop
        padding: 6
        onOpened: Layers.push(pop, function () { pop.closeExplicit(); })
        onClosed: Layers.remove(pop)

        ColumnLayout {
            width: Math.min(320, (Overlay.overlay ? Overlay.overlay.width : 340) - 20)
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 6
                Layout.bottomMargin: 2
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Background tasks")
                    color: Theme.text
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }
                TaskButton {
                    visible: !!root.t.pausable
                    text: qsTr("Pause all")
                    onClicked: Library.allImports("pause-all")
                }
                TaskButton {
                    visible: !root.t.pausable && !!root.t.resumable
                    text: qsTr("Resume all")
                    onClicked: Library.allImports("resume-all")
                }
            }

            Repeater {
                model: root.t.imports || []
                delegate: TaskCard {
                    required property var modelData
                    Layout.fillWidth: true
                    title: modelData.title
                    stateText: modelData.stateText
                    tone: modelData.tone
                    percent: modelData.percent
                    detail: modelData.state === "failed" ? "" : modelData.detail
                    error: modelData.state === "failed" ? modelData.failure : ""
                    errorTail: modelData.state === "failed" ? qsTr("%1 before it stopped.").arg(modelData.failedCount) : ""
                    actions: modelData.state === "failed"
                        ? [{ id: "retry", label: qsTr("Retry") }, { id: "dismiss", label: qsTr("Dismiss") }]
                        : modelData.state === "paused"
                        ? [{ id: "resume", label: qsTr("Resume") }, { id: "cancel", label: qsTr("Cancel"), quiet: true }]
                        : [{ id: "pause", label: qsTr("Pause") }, { id: "cancel", label: qsTr("Cancel"), quiet: true }]
                    onAction: id => Library.importAction(modelData.id, id)
                }
            }
            Repeater {
                model: Library.finishedImports
                delegate: TaskCard {
                    required property var modelData
                    Layout.fillWidth: true
                    title: modelData.title
                    stateText: qsTr("Completed")
                    tone: "done"
                    percent: 100
                    detail: modelData.failedCount
                }
            }
            TaskCard {
                Layout.fillWidth: true
                visible: !!(root.t.downloads && root.t.downloads.count)
                title: qsTr("Original downloads")
                stateText: root.t.downloads && root.t.downloads.percent >= 0 ? root.t.downloads.percent + "%" : qsTr("Running")
                percent: (root.t.downloads && root.t.downloads.percent !== undefined) ? root.t.downloads.percent : -1
                detail: root.t.downloads ? ((root.t.downloads.detail ? root.t.downloads.detail + " · " : "")
                        + qsTr("%n file(s) left. Saved posts stay saved if you cancel.", "", root.t.downloads.count || 0)) : ""
                actions: root.t.downloads && root.t.downloads.jobId ? [{ id: "cancel", label: qsTr("Cancel"), quiet: true }] : []
                onAction: id => Library.jobAction(root.t.downloads.jobId, id)
            }
            Repeater {
                model: root.t.failedJobs || []
                delegate: TaskCard {
                    required property var modelData
                    Layout.fillWidth: true
                    title: qsTr("Original download")
                    stateText: qsTr("Failed")
                    tone: "failed"
                    percent: -2
                    error: modelData.error
                    actions: [{ id: "retry", label: qsTr("Retry") }, { id: "dismiss", label: qsTr("Dismiss") }]
                    onAction: id => Library.jobAction(modelData.id, id)
                }
            }
            TaskCard {
                Layout.fillWidth: true
                visible: (root.t.failedJobCount || 0) > 1
                tone: "failed"
                percent: -2
                detail: root.t.failedExtra > 0 ? qsTr("%1 more failed downloads.").arg(root.t.failedExtra)
                                                : qsTr("%1 failed downloads.").arg(root.t.failedJobCount)
                actions: [{ id: "retry", label: qsTr("Retry all") }, { id: "dismiss", label: qsTr("Dismiss all") }]
                onAction: id => Library.allFailedJobs(id)
            }
            TaskCard {
                Layout.fillWidth: true
                visible: !!root.t.empty && Library.finishedImports.length === 0
                title: qsTr("All tasks finished")
                stateText: qsTr("Completed")
                tone: "done"
                percent: -2
            }
        }
    }
}
