pragma Singleton
import QtQuick
import Panbooru

// Library state shared by the shell: albums, sidebar album lists, saved searches, background
// tasks and the last removal id. Pages listen to `libraryChanged` to reload after jobs finish.
//
//   albums: all albums (maps from AlbumService::listAlbums)
//   albumSidebar: {temporary: [ids], pinned: [ids]}
//   sidebarAlbums: album maps in sidebar order (temporary first, then pinned) with `kind`
//   savedSearches: list from AlbumService::listSavedSearches
//   removalId: id of the last removal still undoable ("" when none); undoRemoval() restores it
//   tasks / taskTone / taskVisible: task bar state (see TaskLogic for the map shape)
//   signal libraryChanged(): background work that was running changed (job finished, import
//       progressed state); also emitted after a drop into a collection or an undo.
//
// Library.start() begins following background work (called by AppShell once the shell is up); stop() ends it.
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

    /** Mark an album open (temporary entry unless pinned). cb(exists): false only for an album that
        is gone. One whose entry could not be stored (a full disk, a backup) opens all the same. */
    function openAlbum(id, cb) {
        AlbumsController.open(id, function (r) { if (cb) cb(r.ok || r.code !== "NOT_FOUND"); });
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
    function refreshRemoval(cb) {
        RemovalsController.refresh(function (id) { if (cb) cb(id); });
    }

    /** Undo `removal`, or the last one without it. cb(ok) */
    function undoRemoval(cb, removal) {
        const id = removal || removalId;
        if (!id) { if (cb) cb(false); return; }
        // A removal that is still going has its import's id and ends with the undo.
        jobs.noteImportEnded(id);
        RemovalsController.undo(id, function (r) {
            if (r.ok) {
                root.refreshAlbums();
                root.libraryChanged();
                Toasts.show(qsTr("Restored"), { id: "removal-undo" });
            } else {
                Toasts.show(r.code === "NOT_FOUND" ? qsTr("Removal can no longer be undone")
                                             : qsTr("Could not restore"), { tone: "info" });
            }
            if (cb) cb(r.ok);
        });
    }

    /** Offer Undo of the removal `id` (from RemovalsController) on a toast. It is about that one only:
        once a newer removal replaced it, it says that it can no longer be undone. Without an id
        there is nothing to undo, only the message. */
    function offerUndo(message, id) {
        if (id) RemovalsController.note(id);
        Toasts.show(message, { id: "removal", duration: 8000,
                               action: id ? { label: qsTr("Undo"),
                                              run: function () { root.undoRemoval(null, id); } } : null });
    }

    // ---- background tasks ----
    // JobsModel/ImportsController refresh themselves on Backend::changed("jobs"|"imports") while
    // `polling` (start()..stop()); there are no timers except the one-shot "done" hold below.
    readonly property bool polling: jobs.active
    property string taskTone: "running"      // running | failed | done
    // The bar stays while its popover is open, even when the last task ends meanwhile.
    readonly property bool taskVisible: _taskShown || taskPopoverOpen
    property bool taskPopoverOpen: false
    property bool _taskShown: false
    property bool _sawActivity: false

    readonly property JobsModel jobs: JobsModel {
        onTasksUpdated: t => root._applyTasks(t)
    }
    readonly property ImportsController imports: ImportsController { source: root.jobs }
    readonly property SearchDownloadsController searchDownloads: SearchDownloadsController {
        onActionFailed: message => Toasts.show(message)
    }
    readonly property var tasks: jobs.tasks
    readonly property var finishedImports: imports.finished

    readonly property Timer _doneTimer: Timer {
        interval: 2600
        onTriggered: {
            if (root.taskTone !== "done" || (root.tasks.imports && root.tasks.imports.length)
                    || (root.tasks.downloads && root.tasks.downloads.count)
                    || (root.tasks.tagCheck && root.tasks.tagCheck.title)
                    || (root.tasks.searchDownloads || []).some(d => d.state !== "done"))
                return;
            root._taskShown = false;
        }
    }

    function start() { jobs.active = true; refresh(); }
    function stop() {
        jobs.active = false;
        _taskShown = false;
        _doneTimer.stop();
        _sawActivity = false;
    }

    function refreshJobs() { jobs.refresh(); }

    function _applyTasks(t) {
        for (const d of t.finishedDownloads || []) {
            const id = d.id;
            Toasts.show(d.written === 1 ? qsTr("Downloaded 1 post to %1").arg(d.name)
                                        : qsTr("Downloaded %1 posts to %2").arg(d.written).arg(d.name), {
                id: "search-download-" + id,
                action: {
                    label: Qt.platform.os === "osx" ? qsTr("Show in Finder") : qsTr("Show in folder"),
                    run: function () { root.searchDownloads.reveal(id); }
                }
            });
        }
        if (t.reload) {
            root.refreshAlbums();
            root.libraryChanged();
        }
        if (t.failed || t.active) {
            root._doneTimer.stop();
            root._taskShown = true;
            root.taskTone = t.failed ? "failed" : "running";
            root._sawActivity = true;
            return;
        }
        if (root._sawActivity && t.completed) {
            root.taskTone = "done";
            root._taskShown = true;
            root._doneTimer.restart();
        } else if (root.taskTone !== "done") {
            root._taskShown = false;
        }
        root._sawActivity = false;
    }

    function jobAction(id, action) {
        if (action === "cancel") jobs.cancel(id);
        else if (action === "retry") jobs.retry(id);
        else if (action === "dismiss") jobs.dismiss(id);
    }
    function allFailedJobs(action) { jobs.actOnFailed(action); }
    function failedGroupAction(ids, action) { jobs.actOn(ids, action); }
    function clearRecent() { imports.clearFinished(); }
    /** A failed original's post (its key: `123`, `rule34.xxx:123`), in a new exploration view
     *  searching for its id on its booru. */
    function openPost(postId) {
        if (!postId) return;
        Workspace.newPostView(postId, false);
        Shell.go("explore");
    }
    /** Where a finished import put its posts: the album, or Favorites. */
    function openImport(view) {
        if (view.destinationKind === "favorite") Shell.go("favorites");
        else if (view.albumId) Shell.openAlbumPage(view.albumId);
    }
    function importAction(id, action) { imports.act(id, action); }
    function downloadAction(id, action) { searchDownloads.act(id, action); }
    // "Pause all" and "Resume all" cover imports and search downloads.
    function allImports(action) {
        const pause = action === "pause-all";
        if (pause) imports.pauseAll();
        else imports.resumeAll();
        for (const d of root.tasks.searchDownloads || []) {
            if (pause && (d.state === "queued" || d.state === "running"))
                searchDownloads.act(d.id, "pause");
            else if (!pause && d.state === "paused")
                searchDownloads.act(d.id, "resume");
        }
    }
}
