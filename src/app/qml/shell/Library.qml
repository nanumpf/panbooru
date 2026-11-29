pragma Singleton
import QtQuick
import Panbooru

// Library state shared by the shell: albums, sidebar album lists, saved searches, background
// tasks and the last removal id. Pages listen to `libraryChanged` to reload after jobs finish.
//
//   albums: all albums (maps from GET /api/library/albums)
//   albumSidebar: {temporary: [ids], pinned: [ids]}
//   sidebarAlbums: album maps in sidebar order (temporary first, then pinned) with `kind`
//   savedSearches: list from GET /api/library/saved-searches
//   removalId: id of the last removal still undoable ("" when none); undoRemoval() restores it
//   tasks / taskTone / taskVisible: task bar state (see TaskLogic for the map shape)
//   signal libraryChanged(): background work that was running changed (job finished, import
//       progressed state); also emitted after a drop into a collection or an undo.
//
// Library.start() begins polling (called by AppShell once signed in); stop() ends it.
QtObject {
    id: root

    // Backed by the typed controllers; they refresh themselves from Backend::changed.
    readonly property var albums: AlbumsController.albums
    readonly property var albumSidebar: AlbumsController.albumSidebar
    readonly property var savedSearches: SavedSearchesController.savedSearches
    readonly property string removalId: RemovalsController.removalId

    readonly property var sidebarAlbums: {
        const byId = {};
        for (const a of albums)
            byId[a.id] = a;
        const out = [];
        for (const id of albumSidebar.temporary || []) {
            if (byId[id])
                out.push(Object.assign({}, byId[id], { kind: "temporary" }));
        }
        for (const id of albumSidebar.pinned || []) {
            if (byId[id])
                out.push(Object.assign({}, byId[id], { kind: "pinned" }));
        }
        return out;
    }

    signal libraryChanged()
    signal albumsLoaded()

    readonly property Connections _albumsLoaded: Connections {
        target: AlbumsController
        function onAlbumsLoaded() { root.albumsLoaded(); }
    }

    // ---- albums ----
    function refreshAlbums(cb) {
        AlbumsController.refresh(cb);
    }

    function refreshSavedSearches(cb) {
        SavedSearchesController.refresh(cb);
    }

    function refresh() {
        refreshAlbums();
        refreshSavedSearches();
    }

    function albumById(id) {
        return albums.find(a => a.id === id) || null;
    }

    function isPinned(id) {
        return (albumSidebar.pinned || []).indexOf(id) >= 0;
    }

    function isTemporary(id) {
        return (albumSidebar.temporary || []).indexOf(id) >= 0;
    }

    /** Mark an album open (temporary entry unless pinned). cb(ok) */
    function openAlbum(id, cb) {
        AlbumsController.open(id, function (r) { if (cb) cb(r.ok); });
    }

    /** Close a temporary album's sidebar entry. cb(ok) */
    function closeAlbum(id, cb) {
        AlbumsController.close(id, function (r) { if (cb) cb(r.ok); });
    }

    function pinAlbum(id, pinned, position, cb) {
        AlbumsController.pin(id, pinned, position === undefined ? -1 : position, false,
                             function (r) { if (cb) cb(r.ok); });
    }

    // ---- drops ----
    /** Add dragged posts to "favorites" or an album id. cb(okCount, total) */
    function addPosts(target, posts, cb) {
        AlbumsController.addPosts(target, posts, function (ok, total) {
            if (total > 0) {
                root.refreshAlbums();
                root.libraryChanged();
            }
            if (cb) cb(ok, total);
        });
    }

    // ---- removal undo ----
    function noteLayout(layout) {
        if (layout && layout.removalId !== undefined)
            RemovalsController.note(layout.removalId || "");
    }

    function refreshRemoval(cb) {
        Api.pageData("/settings", "", function (r) {
            if (r.ok && r.data && r.data.layout)
                root.noteLayout(r.data.layout);
            if (cb) cb(root.removalId);
        });
    }

    function undoRemoval(cb) {
        const id = removalId;
        if (!id) { if (cb) cb(false); return; }
        RemovalsController.undo(id, function (r) {
            if (r.ok) {
                root.refreshAlbums();
                root.libraryChanged();
                Toasts.show(qsTr("Restored"), { id: "removal-undo" });
            } else {
                Toasts.show(r.status === 404 ? qsTr("Removal can no longer be undone")
                                             : qsTr("Could not restore"), { tone: "info" });
            }
            if (cb) cb(r.ok);
        });
    }

    /** Offer Undo on a toast after a removal (id from the removal response or layout). */
    function offerUndo(message, id) {
        if (id) RemovalsController.note(id);
        Toasts.show(message, { id: "removal", duration: 8000,
                               action: { label: qsTr("Undo"), run: function () { root.undoRemoval(); } } });
    }

    // ---- background tasks ----
    property var tasks: ({})
    property string taskTone: "running"      // running | failed | done
    property bool taskVisible: false
    property var finishedImports: []
    property bool polling: false

    readonly property TaskLogic _logic: TaskLogic {}
    property bool _sawActivity: false

    readonly property Timer _poll: Timer {
        interval: Qt.application.state === Qt.ApplicationActive ? 2000 : 10000
        repeat: true
        running: root.polling
        triggeredOnStart: true
        onTriggered: root.refreshJobs()
    }
    readonly property Timer _doneTimer: Timer {
        interval: 2600
        onTriggered: {
            if (root.taskTone !== "done" || (root.tasks.imports && root.tasks.imports.length)
                    || (root.tasks.downloads && root.tasks.downloads.count))
                return;
            root.taskVisible = false;
        }
    }

    function start() { polling = true; refresh(); }
    function stop() {
        polling = false;
        taskVisible = false;
        tasks = ({});
        _logic.reset();
    }

    function refreshJobs() {
        Api.callQuiet("GET", "/api/library/jobs", undefined, function (r) {
            if (!r.ok || !root.polling)
                return;
            const t = root._logic.update(r.data);
            root.tasks = t;
            if (t.finished.length) {
                const list = root.finishedImports.concat(t.finished);
                root.finishedImports = list;
                for (const f of t.finished) {
                    Api.callQuiet("GET", "/api/library/imports/" + Api.encode(f.id), undefined, function (fr) {
                        if (fr.ok && fr.data && fr.data.import) {
                            const fin = root._logic.importView(fr.data.import);
                            root.finishedImports = root.finishedImports.map(e => e.id === fin.id ? fin : e);
                        }
                    });
                }
                const ids = t.finished.map(f => f.id);
                finishTimer.createObject(root, { ids: ids });
            }
            if (t.reload) {
                root.refreshAlbums();
                root.libraryChanged();
            }
            if (t.failed || t.active) {
                root._doneTimer.stop();
                root.taskVisible = true;
                root.taskTone = t.failed ? "failed" : "running";
                root._sawActivity = true;
                return;
            }
            if (root._sawActivity && t.completed) {
                root.taskTone = "done";
                root.taskVisible = true;
                root._doneTimer.restart();
            } else if (root.taskTone !== "done") {
                root.taskVisible = false;
            }
            root._sawActivity = false;
        });
    }

    readonly property Component finishTimer: Component {
        Timer {
            property var ids: []
            interval: 2600
            running: true
            onTriggered: {
                root.finishedImports = root.finishedImports.filter(e => ids.indexOf(e.id) < 0);
                destroy();
            }
        }
    }

    function _jobAction(id, action, cb) {
        Api.call("POST", "/api/library/jobs/" + Api.encode(id) + "/" + action, undefined, function (r) {
            if (r.ok) root.refreshJobs();
            if (cb) cb(r.ok);
        });
    }
    function jobAction(id, action) {
        if (action === "cancel") _logic.noteJobCancelled();
        _jobAction(id, action);
    }
    function allFailedJobs(action) {
        const ids = tasks.failedJobIds || [];
        let left = ids.length;
        if (left === 0) return;
        for (const id of ids)
            _jobAction(id, action, function () { if (--left === 0) root.refreshJobs(); });
    }
    function importAction(id, action) {
        if (action === "cancel") _logic.noteCancelled(id);
        Api.call("POST", "/api/library/imports/" + Api.encode(id) + "/" + action, undefined, function (r) {
            if (r.ok) root.refreshJobs();
        });
    }
    function allImports(action) {
        Api.call("POST", "/api/library/imports/" + action, undefined, function (r) {
            if (r.ok) root.refreshJobs();
        });
    }
}
