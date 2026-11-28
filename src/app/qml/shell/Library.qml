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
// Library.start() begins following background work (called by AppShell once signed in); stop() ends it.
QtObject {
    id: root

    property var albums: []
    property var albumSidebar: ({ temporary: [], pinned: [] })
    property var savedSearches: []
    property string removalId: ""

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

    // ---- albums ----
    function _apply(data) {
        if (!data)
            return;
        if (data.albums)
            albums = data.albums;
        if (data.album) {
            const next = albums.filter(a => a.id !== data.album.id);
            next.push(data.album);
            albums = next;
        }
        if (data.albumSidebar)
            albumSidebar = data.albumSidebar;
    }

    function refreshAlbums(cb) {
        Api.callQuiet("GET", "/api/library/albums", undefined, function (r) {
            if (r.ok) {
                root._apply(r.data);
                root.albumsLoaded();
            }
            if (cb) cb(r);
        });
    }

    function refreshSavedSearches(cb) {
        Api.callQuiet("GET", "/api/library/saved-searches", undefined, function (r) {
            if (r.ok && r.data && r.data.savedSearches)
                root.savedSearches = r.data.savedSearches;
            if (cb) cb(r);
        });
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
        Api.call("POST", "/api/library/albums/" + Api.encode(id) + "/open", undefined, function (r) {
            if (r.ok) root._apply(r.data);
            if (cb) cb(r.ok);
        });
    }

    /** Close a temporary album's sidebar entry. cb(ok) */
    function closeAlbum(id, cb) {
        Api.call("DELETE", "/api/library/albums/" + Api.encode(id) + "/open", undefined, function (r) {
            if (r.ok) root._apply(r.data);
            if (cb) cb(r.ok);
        });
    }

    function pinAlbum(id, pinned, position, cb) {
        const body = { pinned: pinned };
        if (position !== undefined && position >= 0)
            body.position = position;
        Api.call("POST", "/api/library/albums/" + Api.encode(id) + "/pin", body, function (r) {
            if (r.ok) root._apply(r.data);
            if (cb) cb(r.ok);
        });
    }

    // ---- drops ----
    function _dropBody(post) {
        if (post.itemId && !post.mediaRef)
            return { itemId: post.itemId };
        const remote = post.remoteId || (post.mediaRef ? post.id : "");
        if (!remote) // a library post: its id is the item id
            return { itemId: post.id };
        const body = { remoteId: String(remote), tags: post.tags || [], width: post.width,
                       height: post.height };
        if (post.mediaRef) body.mediaRef = post.mediaRef;
        if (post.rating) body.rating = post.rating;
        if (post.score !== undefined) body.score = post.score;
        if (post.postedAt) body.postedAt = post.postedAt;
        return body;
    }

    /** Add dragged posts to "favorites" or an album id. cb(okCount, total) */
    function addPosts(target, posts, cb) {
        const path = target === "favorites" ? "/api/library/favorites"
                   : "/api/library/albums/" + Api.encode(target) + "/items";
        let left = posts.length, ok = 0;
        if (left === 0) { if (cb) cb(0, 0); return; }
        for (const post of posts) {
            Api.call("POST", path, _dropBody(post), function (r) {
                if (r.ok) ++ok;
                if (--left === 0) {
                    root.refreshAlbums();
                    root.libraryChanged();
                    if (cb) cb(ok, posts.length);
                }
            });
        }
    }

    // ---- removal undo ----
    function noteLayout(layout) {
        if (layout && layout.removalId !== undefined)
            removalId = layout.removalId || "";
    }

    property var _removalWaiters: []
    readonly property SettingsController _settings: SettingsController {
        onRemovalIdLoaded: (ok, id) => {
            if (ok)
                root.removalId = id;
            const waiters = root._removalWaiters;
            root._removalWaiters = [];
            for (const waiter of waiters)
                waiter(root.removalId);
        }
    }

    function refreshRemoval(cb) {
        if (cb)
            _removalWaiters.push(cb);
        _settings.loadRemovalId();
    }

    function undoRemoval(cb) {
        const id = removalId;
        if (!id) { if (cb) cb(false); return; }
        Api.call("POST", "/api/library/removals/" + Api.encode(id) + "/undo", undefined, function (r) {
            if (r.ok) {
                root.removalId = "";
                root.refreshAlbums();
                root.libraryChanged();
                Toasts.show(qsTr("Restored"), { id: "removal-undo" });
            } else {
                Toasts.show(r.status === 404 ? qsTr("Removal can no longer be undone")
                                             : qsTr("Could not restore"), { tone: "info" });
                root.removalId = "";
            }
            if (cb) cb(r.ok);
        });
    }

    /** Offer Undo on a toast after a removal (id from the removal response or layout). */
    function offerUndo(message, id) {
        if (id) removalId = id;
        Toasts.show(message, { id: "removal", duration: 8000,
                               action: { label: qsTr("Undo"), run: function () { root.undoRemoval(); } } });
    }

    // ---- background tasks ----
    // JobsModel/ImportsController refresh themselves on Backend::changed("jobs"|"imports") while
    // `polling` (start()..stop()); there are no timers except the one-shot "done" hold below.
    readonly property bool polling: jobs.active
    property string taskTone: "running"      // running | failed | done
    property bool taskVisible: false
    property bool _sawActivity: false

    readonly property JobsModel jobs: JobsModel {
        onTasksUpdated: t => root._applyTasks(t)
    }
    readonly property ImportsController imports: ImportsController { source: root.jobs }
    readonly property var tasks: jobs.tasks
    readonly property var finishedImports: imports.finished

    readonly property Timer _doneTimer: Timer {
        interval: 2600
        onTriggered: {
            if (root.taskTone !== "done" || (root.tasks.imports && root.tasks.imports.length)
                    || (root.tasks.downloads && root.tasks.downloads.count))
                return;
            root.taskVisible = false;
        }
    }

    function start() { jobs.active = true; refresh(); }
    function stop() {
        jobs.active = false;
        taskVisible = false;
        _doneTimer.stop();
        _sawActivity = false;
    }

    function refreshJobs() { jobs.refresh(); }

    function _applyTasks(t) {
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
    }

    function jobAction(id, action) {
        if (action === "cancel") jobs.cancel(id);
        else if (action === "retry") jobs.retry(id);
        else if (action === "dismiss") jobs.dismiss(id);
    }
    function allFailedJobs(action) { jobs.actOnFailed(action); }
    function importAction(id, action) { imports.act(id, action); }
    function allImports(action) {
        if (action === "pause-all") imports.pauseAll();
        else imports.resumeAll();
    }
}
