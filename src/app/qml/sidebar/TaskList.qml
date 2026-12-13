import QtQuick
import QtQuick.Layouts
import Panbooru

// The cards of the task popover, drawn from a TaskLogic view. Pure: it reads only its properties
// and sends actions to `handler`, so the dev gallery (PANBOORU_KIT=tasks) can drive it with
// simulated snapshots.
//
//   handler: { jobAction(id, action), importAction(id, action), downloadAction(id, action),
//              allImports(action), allFailedJobs(action) }
ColumnLayout {
    id: root

    property var t: ({})                // TaskLogic.update() result
    property var finished: []           // import views that just completed
    property var handler: null

    readonly property var dl: t.downloads || ({})
    readonly property bool downloading: !!dl.count

    function importIcon(v) {
        if (v.state === "failed") return "alert";
        if (v.source === "gelbooru-favorites") return "heart";
        return v.operation === "remove" ? "trash" : "book-image";
    }
    readonly property var downloadLabels: ({
        "pause": qsTr("Pause"), "resume": qsTr("Resume"), "cancel": qsTr("Cancel"),
        "retry": qsTr("Retry"), "dismiss": qsTr("Dismiss"), "retry-skipped": qsTr("Retry skipped"),
        "show": Qt.platform.os === "osx" ? qsTr("Show in Finder") : qsTr("Show in folder")
    })
    function downloadActions(v) {
        return (v.actions || []).map(id => ({ id: id, label: root.downloadLabels[id] || id,
                                              quiet: id === "cancel" || id === "dismiss" }));
    }
    function downloadState(v) {
        if (v.state === "failed") return qsTr("Failed");
        if (v.state === "paused") return qsTr("Paused");
        if (v.state === "done") return qsTr("Completed");
        if (v.state === "queued") return qsTr("Queued");
        return v.percent >= 0 ? v.percent + "%" : "";
    }
    function send(fn, a, b) {
        if (root.handler && root.handler[fn]) root.handler[fn](a, b);
    }

    spacing: 4

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.bottomMargin: 2
        Layout.minimumHeight: 24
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
            onClicked: root.send("allImports", "pause-all")
        }
        TaskButton {
            visible: !root.t.pausable && !!root.t.resumable
            text: qsTr("Resume all")
            onClicked: root.send("allImports", "resume-all")
        }
    }

    Repeater {
        model: root.t.imports || []
        delegate: TaskCard {
            required property var modelData
            Layout.fillWidth: true
            icon: root.importIcon(modelData)
            title: modelData.title
            stateText: modelData.stateText
            tone: modelData.tone
            percent: modelData.state === "queued" && modelData.percent < 0 ? 0 : modelData.percent
            detail: modelData.state === "failed" ? "" : modelData.detail
            detailEnd: modelData.state === "failed" ? "" : (modelData.detailEnd || "")
            error: modelData.state === "failed" ? modelData.failure : ""
            errorTail: modelData.state === "failed" ? qsTr("%1 before it stopped.").arg(modelData.failedCount) : ""
            actions: modelData.state === "failed"
                ? [{ id: "retry", label: qsTr("Retry") }, { id: "dismiss", label: qsTr("Dismiss"), quiet: true }]
                : modelData.state === "paused"
                ? [{ id: "resume", label: qsTr("Resume") }, { id: "cancel", label: qsTr("Cancel"), quiet: true }]
                : [{ id: "pause", label: qsTr("Pause") }, { id: "cancel", label: qsTr("Cancel"), quiet: true }]
            onAction: id => root.send("importAction", modelData.id, id)
        }
    }
    // Search downloads (docs/features/search-downloads.md): they stay until dismissed.
    Repeater {
        model: root.t.searchDownloads || []
        delegate: TaskCard {
            required property var modelData
            Layout.fillWidth: true
            icon: modelData.state === "failed" ? "alert" : modelData.state === "done" ? "check" : "download"
            title: modelData.title
            stateText: root.downloadState(modelData)
            tone: modelData.tone
            percent: modelData.state === "queued" && modelData.percent < 0 ? 0 : modelData.percent
            detail: modelData.state === "failed" ? "" : modelData.detail
            detailEnd: modelData.state === "failed" ? "" : (modelData.detailEnd || "")
            error: modelData.state === "failed" ? modelData.failure : ""
            note: modelData.skipped > 0
                ? (modelData.skipped === 1 ? qsTr("1 post could not be downloaded")
                                           : qsTr("%1 posts could not be downloaded").arg(modelData.skipped))
                : ""
            actions: root.downloadActions(modelData)
            onAction: id => root.send("downloadAction", modelData.id, id)
        }
    }
    Repeater {
        model: root.finished
        delegate: TaskCard {
            required property var modelData
            Layout.fillWidth: true
            icon: "check"
            title: modelData.title
            stateText: qsTr("Completed")
            tone: "done"
            percent: 100
            detail: modelData.failedCount
        }
    }
    TaskCard {
        Layout.fillWidth: true
        visible: root.downloading
        icon: "download"
        // Files left in the title, files done and rate in the detail's two slots: no separators.
        title: (root.dl.count || 0) === 1 ? qsTr("Downloading 1 original")
                                           : qsTr("Downloading %1 originals").arg(root.dl.count || 0)
        stateText: root.dl.percent >= 0 ? root.dl.percent + "%" : ""
        percent: root.dl.percent !== undefined ? root.dl.percent : -1
        detail: root.dl.sizes || ""
        detailEnd: root.dl.rate || ""
        note: root.dl.jobId ? qsTr("Saved posts stay saved if you cancel.") : ""
        actions: root.dl.jobId ? [{ id: "cancel", label: qsTr("Cancel"), quiet: true }] : []
        onAction: id => root.send("jobAction", root.dl.jobId, id)
    }
    Repeater {
        model: root.t.failedJobs || []
        delegate: TaskCard {
            required property var modelData
            Layout.fillWidth: true
            icon: "alert"
            title: qsTr("Original download")
            stateText: qsTr("Failed")
            tone: "failed"
            percent: -2
            error: modelData.error
            actions: [{ id: "retry", label: qsTr("Retry") }, { id: "dismiss", label: qsTr("Dismiss"), quiet: true }]
            onAction: id => root.send("jobAction", modelData.id, id)
        }
    }
    TaskCard {
        Layout.fillWidth: true
        visible: (root.t.failedJobCount || 0) > 1
        tone: "failed"
        percent: -2
        detail: root.t.failedExtra > 0 ? qsTr("%1 more failed downloads.").arg(root.t.failedExtra)
                                        : qsTr("%1 failed downloads.").arg(root.t.failedJobCount)
        actions: [{ id: "retry", label: qsTr("Retry all") }, { id: "dismiss", label: qsTr("Dismiss all"), quiet: true }]
        onAction: id => root.send("allFailedJobs", id)
    }
    TaskCard {
        Layout.fillWidth: true
        visible: !!root.t.empty && root.finished.length === 0
        icon: "check"
        title: qsTr("All tasks finished")
        stateText: qsTr("Completed")
        tone: "done"
        percent: -2
    }
}
