import QtQuick
import QtQuick.Layouts
import Panbooru

// The cards of the task popover, drawn from a TaskLogic view. Pure: it reads only its properties
// and sends actions to `handler`, so the dev gallery (PANBOORU_KIT=tasks) can drive it with
// simulated snapshots.
//
// Order: failed tasks first (red takes priority on the bar too), then running, paused and queued
// ones, then search downloads that are done, then Recent (imports that finished).
//
//   handler: { jobAction(id, action), importAction(id, action), downloadAction(id, action),
//              allImports(action), failedGroupAction(ids, action), openPost(postId),
//              openImport(view), clearRecent() }
ColumnLayout {
    id: root

    property var t: ({})                // TaskLogic.update() result
    property var finished: []           // finished import views, newest first (finishedAt)
    property var handler: null
    /// A card or Recent row sent the owner elsewhere: the popover should close.
    signal navigated()

    readonly property var dl: t.downloads || ({})
    readonly property var entries: root.build()
    // Thumbnails that failed to load: a card is rebuilt when its task changes state, and these are
    // not requested again each time.
    property var brokenThumbs: ({})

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

    function importEntry(v) {
        const failed = v.state === "failed", queued = v.state === "queued";
        return {
            kind: "import", id: v.id, icon: root.importIcon(v), title: v.title,
            stateText: v.stateText, tone: v.tone,
            percent: failed || queued ? -2 : v.percent,
            detail: failed ? "" : queued ? qsTr("Waiting to start") : v.detail,
            detailEnd: failed || queued ? "" : (v.detailEnd || ""),
            error: failed ? v.failure : "",
            errorTail: failed ? qsTr("%1 before it stopped.").arg(v.failedCount) : "",
            actions: failed ? [{ id: "retry", label: qsTr("Retry") }]
                   : v.state === "paused" ? [{ id: "resume", label: qsTr("Resume") }]
                   : queued ? [] : [{ id: "pause", label: qsTr("Pause") }],
            closeAction: failed ? { id: "dismiss", label: qsTr("Dismiss") } : { id: "cancel", label: qsTr("Cancel") }
        };
    }
    function downloadEntry(v) {
        const failed = v.state === "failed", queued = v.state === "queued";
        const ids = v.actions || [];
        const close = ids.indexOf("cancel") >= 0 ? "cancel" : ids.indexOf("dismiss") >= 0 ? "dismiss" : "";
        return {
            kind: "download", id: v.id,
            icon: failed ? "alert" : v.state === "done" ? "check" : "download",
            title: v.title, stateText: v.stateText || "", tone: v.tone,
            percent: failed || queued ? -2 : v.percent,
            detail: failed ? "" : queued ? qsTr("Waiting to start") : v.detail,
            detailEnd: failed || queued ? "" : (v.detailEnd || ""),
            error: failed ? v.failure : "",
            note: v.skipped > 0
                ? (v.skipped === 1 ? qsTr("1 post could not be downloaded")
                                   : qsTr("%1 posts could not be downloaded").arg(v.skipped))
                : "",
            actions: ids.filter(id => id !== close && !(queued && id === "pause"))
                        .map(id => ({ id: id, label: root.downloadLabels[id] || id })),
            closeAction: close ? { id: close, label: root.downloadLabels[close] } : null
        };
    }
    function groupEntry(g) {
        return {
            kind: "group", ids: g.ids, icon: "alert", title: g.title,
            stateText: qsTr("Failed"), tone: "failed", percent: -2, error: g.message,
            posts: g.posts || [], morePosts: g.extra || 0,
            actions: [{ id: "retry", label: g.count > 1 ? qsTr("Retry all") : qsTr("Retry") }],
            closeAction: { id: "dismiss", label: g.count > 1 ? qsTr("Dismiss all") : qsTr("Dismiss") }
        };
    }
    function originalsEntry() {
        const sizes = root.dl.count > 1 ? root.dl.sizes : "";
        return {
            kind: "originals", id: root.dl.jobId || "", icon: "download", title: root.dl.title || "",
            stateText: root.dl.percent >= 0 ? root.dl.percent + "%" : "",
            tone: "running", percent: root.dl.percent !== undefined ? root.dl.percent : -1,
            detail: root.dl.bytes || (sizes ? qsTr("%1 files").arg(sizes) : ""),
            note: root.dl.jobId ? qsTr("Saved posts stay saved if you cancel.") : "",
            actions: [],
            closeAction: root.dl.jobId ? { id: "cancel", label: qsTr("Cancel") } : null
        };
    }
    // The safe-mode tag check: progress only, nothing to press.
    function tagCheckEntry(v) {
        return {
            kind: "tagCheck", icon: "shield", title: v.title, stateText: v.stateText,
            tone: "running", percent: v.percent, detail: v.detail,
            note: qsTr("Lets suggestions leave out explicit tags without waiting."), actions: [], closeAction: null
        };
    }
    function build() {
        const failed = [], live = [], ended = [];
        for (const v of root.t.imports || [])
            (v.state === "failed" ? failed : live).push(root.importEntry(v));
        for (const v of root.t.searchDownloads || [])
            (v.state === "failed" ? failed : v.state === "done" ? ended : live).push(root.downloadEntry(v));
        for (const g of root.t.failedGroups || [])
            failed.push(root.groupEntry(g));
        if (root.dl.count) live.push(root.originalsEntry());
        if (root.t.tagCheck && root.t.tagCheck.title) live.push(root.tagCheckEntry(root.t.tagCheck));
        return failed.concat(live, ended).map(e => Object.assign(e, { key: root.entryKey(e) }));
    }
    // A card stays through updates (a pressed button still clicks, the focus stays), as long as its
    // x means the same: a press on Cancel must not dismiss the task when it fails meanwhile.
    function entryKey(e) {
        return [e.kind, e.kind === "group" ? e.error : e.id || "", e.closeAction ? e.closeAction.label : ""].join("\n");
    }
    function act(e, id) {
        if (e.kind === "import") root.send("importAction", e.id, id);
        else if (e.kind === "download") root.send("downloadAction", e.id, id);
        else if (e.kind === "group") root.send("failedGroupAction", e.ids, id);
        else if (e.kind === "originals") root.send("jobAction", e.id, id);
    }
    function send(fn, a, b) {
        if (root.handler && root.handler[fn]) root.handler[fn](a, b);
    }
    function finishedTime(ms) {
        return ms ? Qt.formatTime(new Date(ms), Locale.ShortFormat) : "";
    }

    spacing: 4

    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.bottomMargin: 2
        Layout.minimumHeight: 24
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: root.t.summary || qsTr("Background tasks")
            color: Theme.text
            font.pixelSize: 13
            font.weight: Font.Medium
            font.features: { "tnum": 1 }
            elide: Text.ElideRight
            Accessible.role: Accessible.Heading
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
        model: KeyedListModel { key: "key"; items: root.entries }
        delegate: TaskCard {
            required property var modelData
            Layout.fillWidth: true
            icon: modelData.icon
            title: modelData.title
            stateText: modelData.stateText || ""
            tone: modelData.tone
            percent: modelData.percent
            detail: modelData.detail || ""
            detailEnd: modelData.detailEnd || ""
            note: modelData.note || ""
            error: modelData.error || ""
            errorTail: modelData.errorTail || ""
            actions: modelData.actions || []
            closeAction: modelData.closeAction || null
            posts: modelData.posts || []
            morePosts: modelData.morePosts || 0
            brokenThumbs: root.brokenThumbs
            onThumbFailed: itemId => root.brokenThumbs[itemId] = true
            onAction: id => root.act(modelData, id)
            onOpenPost: postId => { root.send("openPost", postId); root.navigated(); }
        }
    }

    Text {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.topMargin: 2
        Layout.bottomMargin: 4
        visible: root.entries.length === 0 && root.finished.length === 0
        text: qsTr("Nothing is running.")
        color: Theme.textMuted
        font.pixelSize: 11
    }

    // ---- Recent: imports that finished, until cleared ----
    RowLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 6
        Layout.topMargin: root.entries.length ? 6 : 0
        Layout.minimumHeight: 24
        visible: root.finished.length > 0
        Text {
            Layout.fillWidth: true
            text: qsTr("Recent")
            color: Theme.textMuted
            font.pixelSize: 11
            font.weight: Font.Medium
            Accessible.role: Accessible.Heading
        }
        TaskButton {
            text: qsTr("Clear")
            quiet: true
            onClicked: root.send("clearRecent")
        }
    }
    Repeater {
        model: root.finished
        delegate: Rectangle {
            id: row
            required property var modelData
            readonly property bool opens: modelData.destinationKind === "favorite" || !!modelData.albumId
            Layout.fillWidth: true
            implicitHeight: rowCol.implicitHeight + 14
            radius: 7
            color: rowHover.hovered && opens ? Theme.taskCardBg : "transparent"
            activeFocusOnTab: opens
            Accessible.role: opens ? Accessible.Button : Accessible.StaticText
            Accessible.name: [modelData.title, qsTr("Completed"), modelData.failedCount].join(", ")
            Accessible.onPressAction: row.open()
            Keys.onReturnPressed: row.open()
            Keys.onSpacePressed: row.open()
            function open() {
                if (!opens) return;
                root.send("openImport", modelData);
                root.navigated();
            }

            ColumnLayout {
                id: rowCol
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10
                anchors.topMargin: 7
                anchors.bottomMargin: 7
                spacing: 2
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 7
                    Icon { name: "check"; size: 13; color: Theme.green; Layout.alignment: Qt.AlignVCenter }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: row.modelData.title
                        color: Theme.taskTitle
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: root.finishedTime(row.modelData.finishedAt)
                        color: Theme.textMuted
                        font.pixelSize: 11
                        font.features: { "tnum": 1 }
                    }
                }
                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    Layout.leftMargin: 20
                    text: row.modelData.failedCount || ""
                    visible: text !== ""
                    color: Theme.textMuted
                    font.pixelSize: 11
                    font.features: { "tnum": 1 }
                    elide: Text.ElideRight
                }
            }
            FocusRing { shown: row.activeFocus; baseRadius: 7 }
            HoverHandler { id: rowHover; cursorShape: row.opens ? Qt.PointingHandCursor : Qt.ArrowCursor }
            TapHandler { enabled: row.opens; onTapped: row.open() }
        }
    }
}
