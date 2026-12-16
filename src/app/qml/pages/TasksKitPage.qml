import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Dev-only gallery of every background-task state, with simulated progress. Start the app with
// PANBOORU_KIT=tasks. Each scenario feeds raw `JobService::list` snapshots into its own real
// TaskLogic, so every string and number comes from the same code as the live sidebar; only the
// snapshots are made up. Actions are logged and change the simulation where it makes sense
// (pause, resume, cancel, retry, dismiss). Pass --shot=<prefix> to save screenshots and quit.
Item {
    id: page

    property int tick: 0                // 4 ticks per second, like a busy download
    property bool running: true
    property real speed: 1

    Timer {
        interval: 250 / page.speed
        repeat: true
        running: page.running
        onTriggered: page.tick++
    }

    // ---- simulation helpers ----
    readonly property real mb: 1000 * 1000
    function wave(k, period) { return 0.5 + 0.5 * Math.sin(k * 2 * Math.PI / period); }
    function noisyRate(k, base) { return base * (0.55 + 0.45 * wave(k, 13) + 0.25 * wave(k * 7, 5)); }
    function job(id, state, progress, error, postId) {
        return { id: id, state: state, progress: progress || 0, error: error || "", itemId: "item-" + id,
                 postId: postId || null };
    }
    function imp(o) {
        const v = Object.assign({ id: "imp", state: "leased", operation: "add", source: "query",
                                  destinationName: "Wallpapers", addedCount: 0 }, o);
        v.destinationKind = v.source === "gelbooru-favorites" ? "favorite" : "album";
        v.albumId = v.destinationKind === "album" ? "album-" + v.destinationName : null;
        return v;
    }

    // Each scenario: snapshot(k, s) returns raw jobs data for tick k; s is per-scenario state that
    // actions may change (paused, cancelled, dismissed, ...). A scenario loops every `cycle` ticks.
    readonly property var scenarios: [
        {
            name: "Original download, one file",
            note: "Leased job with a known size and a jittery rate. Watch that nothing shifts.",
            cycle: 120,
            snapshot: function (k, s) {
                const total = 48.6 * page.mb;
                const t = Math.min(k, 100);
                if (k >= 100) return { jobs: [], imports: [] };
                const loaded = total * Math.pow(t / 100, 1.15);
                return { jobs: [page.job("d1", "leased", t / 100)],
                         transfer: { loaded: loaded, total: total, bytesPerSecond: page.noisyRate(k, 2.4 * page.mb) },
                         imports: [] };
            }
        },
        {
            name: "Original downloads, batch",
            note: "Twelve files. Sizes are unknown for the first second (indeterminate), then the total grows as headers arrive.",
            cycle: 180,
            snapshot: function (k, s) {
                const n = Math.max(0, 12 - Math.floor(k / 13));
                if (n === 0) return { jobs: [], imports: [] };
                const jobs = [];
                for (let i = 0; i < n; ++i) jobs.push(page.job("b" + i, i < 3 ? "leased" : "queued", 0));
                if (k < 4) return { jobs: jobs, imports: [] };
                const total = (40 + Math.min(k, 40) * 6.5) * page.mb;
                const loaded = Math.min(total, total * (k / 160));
                return { jobs: jobs, transfer: { loaded: loaded, total: total, bytesPerSecond: page.noisyRate(k, 6.8 * page.mb) },
                         imports: [] };
            }
        },
        {
            name: "Original download, queued",
            note: "One queued job: the only case with a Cancel button.",
            cycle: 0,
            snapshot: function (k, s) {
                return { jobs: s.cancelled ? [] : [page.job("q1", "queued", 0)], imports: [] };
            }
        },
        {
            name: "Add to album",
            note: "Import from a search: checked count, added count and percent.",
            cycle: 200,
            snapshot: function (k, s) {
                const total = 1840;
                s.ex = Math.min(total, (s.ex || 0) + (s.paused ? 0 : 11 + (k % 5)));
                if (s.ex >= total || s.cancelled) return { jobs: [], imports: [] };
                return { jobs: [], imports: [page.imp({ id: "a1", state: s.paused ? "paused" : "leased",
                         examined: s.ex, total: total, addedCount: Math.floor(s.ex * 0.71) })] };
            }
        },
        {
            name: "Remove from album",
            note: "Removal without an examined count: \"x of y removed\".",
            cycle: 140,
            snapshot: function (k, s) {
                const total = 320;
                const n = Math.min(total, k * 3);
                if (n >= total || s.cancelled) return { jobs: [], imports: [] };
                return { jobs: [], imports: [page.imp({ id: "r1", operation: "remove", destinationName: "Old stuff",
                         addedCount: n, total: total, state: s.paused ? "paused" : "leased" })] };
            }
        },
        {
            name: "Gelbooru favorites",
            note: "Listing (no total, then an estimate), fetching details, saving, then completed.",
            cycle: 220,
            snapshot: function (k, s) {
                const total = 2410;
                let o;
                if (k < 16) o = { stage: "listing" };
                else if (k < 40) o = { stage: "listing", total: total };
                else if (k < 140) o = { stage: "details", total: total, examined: Math.round((k - 40) / 100 * total) };
                else if (k < 190) o = { stage: "saving", total: total, examined: total, addedCount: Math.round((k - 140) / 50 * 2398) };
                else return { jobs: [], imports: [] };
                return { jobs: [], imports: [page.imp(Object.assign({ id: "g1", source: "gelbooru-favorites",
                         destinationName: "Favorites" }, o))] };
            }
        },
        {
            name: "Paused import",
            note: "Paused at 37 percent. Resume all appears in the header.",
            cycle: 0,
            snapshot: function (k, s) {
                if (s.cancelled) return { jobs: [], imports: [] };
                const st = s.resumed ? "leased" : "paused";
                if (s.resumed) s.ex = Math.min(1000, (s.ex || 370) + 6);
                return { jobs: [], imports: [page.imp({ id: "p1", state: st, destinationName: "Sketches",
                         examined: s.ex || 370, total: 1000, addedCount: Math.floor((s.ex || 370) * 0.4) })] };
            }
        },
        {
            name: "Search download",
            note: "A search downloads into a folder: pause, resume and cancel it; done stays until dismissed.",
            cycle: 0,
            snapshot: function (k, s) {
                if (s.cancelled || s.dismissed) return { jobs: [], imports: [], searchDownloads: [] };
                if (!s.paused) s.n = Math.min(240, (s.n || 0) + 4);
                const done = s.n >= 240;
                return { jobs: [], imports: [], searchDownloads: [{
                    id: "sd1", name: "blue_sky", folderName: "blue_sky",
                    state: done ? "done" : s.paused ? "paused" : "running", phase: "walk", error: "",
                    written: s.n - (s.n > 100 ? 2 : 0), skipped: s.n > 100 ? 2 : 0, bytes: s.n * 1.8 * page.mb,
                    total: 240 }] };
            }
        },
        {
            name: "Several imports",
            note: "Two running and one queued. The bar caption switches to \"3 imports\", with the average percent on the right.",
            cycle: 240,
            snapshot: function (k, s) {
                return { jobs: [], imports: [
                    page.imp({ id: "m1", destinationName: "Landscapes", examined: Math.min(600, k * 4), total: 600,
                               addedCount: Math.min(600, k * 3) }),
                    page.imp({ id: "m2", operation: "remove", destinationName: "Inbox", addedCount: Math.min(90, k), total: 90 }),
                    page.imp({ id: "m3", state: "queued", destinationName: "Portraits" })
                ] };
            }
        },
        {
            name: "Failed import",
            note: "Gelbooru rejected the API key while importing favorites.",
            cycle: 0,
            snapshot: function (k, s) {
                if (s.dismissed) return { jobs: [], imports: [] };
                return { jobs: [], imports: [page.imp({ id: "f1", state: "failed", source: "gelbooru-favorites",
                         destinationName: "Favorites", addedCount: 212, total: 2410, error: "source auth required" })] };
            }
        },
        {
            name: "Failed download",
            note: "A single original that could not be verified.",
            cycle: 0,
            snapshot: function (k, s) {
                return { jobs: s.dismissed ? [] : [page.job("x1", "failed", 0, "verification failed", "9120334")], imports: [] };
            }
        },
        {
            name: "Many failed downloads",
            note: "Ten failures, grouped by message: each group shows its posts (click one to open it) and retries or dismisses together.",
            cycle: 0,
            snapshot: function (k, s) {
                const errs = ["unavailable", "verification failed", "timeout", "unavailable", "http 503", "unavailable",
                              "unavailable", "unavailable", "unavailable", "unavailable"];
                const jobs = errs.map((e, i) => page.job("y" + i, "failed", 0, e, String(8800120 + i * 37)))
                                 .filter(j => !(s.gone || {})[j.id]);
                return { jobs: jobs, imports: [] };
            }
        },
        {
            name: "Everything at once",
            note: "Downloads, an import and a failure together.",
            cycle: 200,
            snapshot: function (k, s) {
                const total = 210 * page.mb;
                return {
                    jobs: [page.job("z1", "leased", 0), page.job("z2", "queued", 0), page.job("z3", "queued", 0),
                           page.job("z4", "failed", 0, "unavailable", "7731002")],
                    transfer: { loaded: total * Math.min(1, k / 190), total: total, bytesPerSecond: page.noisyRate(k, 4.1 * page.mb) },
                    imports: [page.imp({ id: "e1", destinationName: "Reference", examined: Math.min(450, k * 3), total: 450,
                                         addedCount: Math.min(450, k * 2) })]
                };
            }
        },
        {
            name: "Finishing",
            note: "An import completes: it moves to Recent (click it to open the album), the bar says \"All tasks finished\", then hides.",
            cycle: 80,
            snapshot: function (k, s) {
                if (k >= 30) return { jobs: [], imports: [] };
                return { jobs: [], imports: [page.imp({ id: "c1", destinationName: "Done soon", examined: 270 + k * 1, total: 300,
                         addedCount: 120 + k })] };
            }
        },
        {
            name: "Nothing running",
            note: "Empty snapshot, popover opened by hand.",
            cycle: 0,
            snapshot: function (k, s) { return { jobs: [], imports: [] }; }
        }
    ]

    Rectangle { anchors.fill: parent; color: Theme.background }

    Flickable {
        id: flick
        WheelScroller { flickable: flick }
        anchors.fill: parent
        contentWidth: width
        contentHeight: content.implicitHeight + 64
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}

        ColumnLayout {
            id: content
            x: 32
            y: 28
            width: flick.width - 64
            spacing: 18

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                Text { text: "Background tasks"; color: Theme.text; font.pixelSize: 25; font.weight: Font.Medium
                       Layout.fillWidth: true }
                Text { text: "Speed"; color: Theme.textMuted; font.pixelSize: 12 }
                PbComboBox {
                    implicitWidth: 96
                    model: ["0.5×", "1×", "2×", "4×"]
                    currentIndex: 1
                    onActivated: i => page.speed = [0.5, 1, 2, 4][i]
                }
                PbButton {
                    text: page.running ? "Pause simulation" : "Resume simulation"
                    onClicked: page.running = !page.running
                }
                PbButton { text: "Restart"; onClicked: { page.tick = 0; grid.restart(); } }
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: "Each scenario shows the sidebar bar (click it for the real popover) above the popover's cards drawn inline. Strings come from TaskLogic; only the snapshots are simulated. Last action: " + (page.lastAction || "none")
                color: Theme.textMuted
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }

            Flow {
                id: grid
                Layout.fillWidth: true
                spacing: 16
                signal restart()

                Repeater {
                    model: page.scenarios
                    delegate: Rectangle {
                        id: cell
                        required property var modelData
                        required property int index
                        readonly property var sc: modelData
                        property var s: ({})
                        property int start: 0
                        property var view: ({})
                        property string tone: "running"
                        property bool barVisible: true
                        property var finished: []
                        property int doneAt: -1
                        property int finishedAt: -1
                        readonly property TaskLogic logic: TaskLogic {}

                        width: 364
                        height: 14 + header.implicitHeight + 14 + barBox.height + 12 + list.implicitHeight + 12 + 16
                        radius: 12
                        color: "#11141a"
                        border.width: 1
                        border.color: "#20252e"

                        function reset() {
                            s = ({});
                            start = page.tick;
                            finished = [];
                            doneAt = -1;
                            finishedAt = -1;
                            logic.reset();
                            step();
                        }
                        function step() {
                            let k = page.tick - start;
                            if (sc.cycle > 0 && k >= sc.cycle) { reset(); return; }
                            const v = logic.update(sc.snapshot(k, s));
                            if (v.finished.length)
                                finished = v.finished.map(f => Object.assign({ finishedAt: Date.now() }, f)).concat(finished).slice(0, 5);
                            // Same tone rules as Library._applyTasks.
                            if (v.failed || v.active) {
                                tone = v.failed ? "failed" : "running";
                                barVisible = true;
                                doneAt = -1;
                            } else if (v.completed) {
                                tone = "done";
                                barVisible = true;
                                doneAt = page.tick;
                            } else if (tone === "done" && doneAt >= 0 && page.tick - doneAt > 10) {
                                barVisible = sc.name === "Nothing running";
                            } else if (tone !== "done") {
                                barVisible = sc.name === "Nothing running";
                            }
                            view = v;
                        }

                        Connections {
                            target: page
                            function onTickChanged() { cell.step(); }
                        }
                        Connections {
                            target: grid
                            function onRestart() { cell.reset(); }
                        }
                        Component.onCompleted: reset()

                        readonly property var handler: ({
                            jobAction: function (id, a) { page.log(cell.sc.name, a + " " + id); if (a === "cancel") cell.s.cancelled = true;
                                                          if (a === "dismiss") cell.s.dismissed = true; },
                            importAction: function (id, a) {
                                page.log(cell.sc.name, a + " " + id);
                                if (a === "pause") cell.s.paused = true;
                                if (a === "resume") { cell.s.paused = false; cell.s.resumed = true; }
                                if (a === "cancel") { cell.s.cancelled = true; cell.logic.noteCancelled(id); }
                                if (a === "dismiss") cell.s.dismissed = true;
                            },
                            downloadAction: function (id, a) {
                                page.log(cell.sc.name, a + " " + id);
                                if (a === "pause") cell.s.paused = true;
                                if (a === "resume") cell.s.paused = false;
                                if (a === "cancel") cell.s.cancelled = true;
                                if (a === "dismiss") cell.s.dismissed = true;
                            },
                            allImports: function (a) { page.log(cell.sc.name, a);
                                                       if (a === "pause-all") cell.s.paused = true;
                                                       else { cell.s.paused = false; cell.s.resumed = true; } },
                            failedGroupAction: function (ids, a) {
                                page.log(cell.sc.name, a + " " + ids.join(", "));
                                if (a === "dismiss" || a === "retry") {
                                    const gone = Object.assign({}, cell.s.gone || {});
                                    for (const id of ids) gone[id] = true;
                                    cell.s.gone = gone;
                                    if (ids.indexOf("x1") >= 0) cell.s.dismissed = true;
                                }
                            },
                            openPost: function (postId) { page.log(cell.sc.name, "open post " + postId); },
                            openImport: function (v) { page.log(cell.sc.name, "open " + (v.albumId || v.destinationKind)); },
                            clearRecent: function () { page.log(cell.sc.name, "clear recent"); cell.finished = []; },
                            refreshJobs: function () {}
                        })

                        ColumnLayout {
                            id: header
                            x: 16
                            y: 14
                            width: parent.width - 32
                            spacing: 3
                            Text { textFormat: Text.PlainText; text: cell.sc.name; color: Theme.text; font.pixelSize: 14; font.weight: Font.Medium }
                            Text { Layout.fillWidth: true; text: cell.sc.note; color: Theme.textFaint; font.pixelSize: 11
                                   textFormat: Text.PlainText
                                   wrapMode: Text.Wrap }
                        }

                        // Sidebar stand-in at the default sidebar width.
                        Rectangle {
                            id: barBox
                            x: 16
                            y: header.y + header.implicitHeight + 14
                            width: Theme.sidebarWidth
                            height: 62
                            radius: 8
                            color: "#0e1015"
                            border.width: 1
                            border.color: "#1c2028"
                            TaskBar {
                                width: parent.width
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 6
                                visible: cell.barVisible
                                t: cell.view
                                tone: cell.tone
                                finished: cell.finished
                                handler: cell.handler
                            }
                            Text {
                                visible: !cell.barVisible
                                anchors.centerIn: parent
                                text: "bar hidden"
                                color: "#4a5160"
                                font.pixelSize: 11
                            }
                        }

                        // Popover cards, inline.
                        Rectangle {
                            x: 16
                            y: barBox.y + barBox.height + 12
                            width: 320 + 12
                            height: list.implicitHeight + 12
                            radius: 10
                            color: Theme.popupBg
                            border.width: 1
                            border.color: Theme.popupBorder
                            TaskList {
                                id: list
                                x: 6
                                y: 6
                                width: 320
                                t: cell.view
                                finished: cell.finished
                                handler: cell.handler
                            }
                        }
                    }
                }
            }
        }
    }

    property string lastAction: ""
    function log(scenario, what) {
        lastAction = scenario + ": " + what;
        console.log("[tasks-kit]", lastAction);
    }

    // `--shot=<prefix>` saves three screenshots (top, middle, bottom) as <prefix>N.png, then quits.
    Timer {
        running: Qt.application.arguments.some(a => a.startsWith("--shot="))
        interval: 3000
        repeat: true
        property int n: 0
        onTriggered: {
            const base = Qt.application.arguments.find(a => a.startsWith("--shot=")).slice(7);
            const i = n++;
            if (i === 1) flick.contentY = Math.max(0, flick.contentHeight - flick.height) / 2;
            if (i === 2) flick.contentY = flick.contentHeight - flick.height;
            page.grabToImage(r => {
                r.saveToFile(base + i + ".png");
                if (i >= 2) Qt.quit();
            });
        }
    }
}
