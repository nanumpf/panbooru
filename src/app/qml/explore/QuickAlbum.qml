pragma Singleton
import QtQuick
import Panbooru

// Album membership helpers and the quick-add target (ports of album-members.svelte.ts,
// quick-album.svelte.ts and the album helpers of selection.svelte.ts). Target state itself is
// kept by the `Selection` singleton (persisted per view).
//
//   QuickAlbum.target(viewId)                 {id, name} or {}; in a safe workspace also {} for an
//                                             album that is not shown there (it stays armed)
//   QuickAlbum.inAlbum(albumId, postId)       reactive on `revision` (membership of loaded posts)
//   QuickAlbum.sync(albumId, ids)             look up which posts are in the album
//                                             (both take acted keys, ViewerSupport.actId)
//   QuickAlbum.toggle(viewId, dragPost, cb)   cb("add" | "remove" | "failed" | "gone" | "noop")
//   QuickAlbum.undo(cb)                       remove the most recent quick add (60 s), cb(ok)
//   QuickAlbum.loadChoices(dragPosts, cb)     cb({albums, memberships} | null)
//   QuickAlbum.applyChoice(albumId, dragPosts, memberships, cb)  cb("add"|"remove"|"failed"|"noop")
//   QuickAlbum.createAlbum(name, cb)          cb({id} | {message})
//   QuickAlbum.dragPost(post, itemId)         the map shape the Selection helpers expect
//   QuickAlbum.invalidate()                   membership may have changed elsewhere
QtObject {
    id: root

    property int revision: 0
    property int epoch: 0
    property var _members: ({})
    property var _checked: ({})

    function target(viewId) {
        const armed = Selection.quickRevision >= 0 ? Selection.quickTarget(viewId) : ({});
        if (!armed.id || !Workspace.safeMode)
            return armed;
        // The list can still be the one of the workspace before, hence the album's own mark.
        return Library.albums.some(a => a.id === armed.id && a.showInSafeMode) ? armed : ({});
    }

    function inAlbum(albumId, postId) {
        revision;
        return _members[albumId + ":" + postId] === true;
    }

    function setInAlbum(albumId, postId, present) {
        _checked[albumId + ":" + postId] = true;
        if (present) _members[albumId + ":" + postId] = true;
        else delete _members[albumId + ":" + postId];
        revision += 1;
    }

    function invalidate() {
        _checked = ({});
        epoch += 1;
    }

    // Membership is cached per album id; a workspace switch (which can change safe mode and so
    // which albums and posts exist) drops it entirely.
    property Connections _workspaceWatch: Connections {
        target: Workspace
        function onWorkspaceChanged() {
            root._members = ({});
            root.invalidate();
            root.revision += 1;
        }
    }

    // An album changed, here or elsewhere (a drop in the sidebar, the album's page, an import).
    property Connections _albumWatch: Connections {
        target: AlbumMembershipController
        function onMembershipChanged() { root.invalidate(); }
    }

    function sync(albumId, ids) {
        const fresh = [];
        for (const id of ids) {
            const key = albumId + ":" + id;
            if (!_checked[key]) {
                _checked[key] = true;
                fresh.push(String(id));
            }
        }
        for (let start = 0; start < fresh.length; start += 200) {
            const chunk = fresh.slice(start, start + 200);
            AlbumMembershipController.lookup(albumId, chunk, function (r) {
                if (!r.ok) {
                    for (const id of chunk)
                        delete root._checked[albumId + ":" + id];
                    return;
                }
                const found = {};
                for (const id of (r.data.members || []))
                    found[id] = true;
                for (const id of chunk) {
                    if (found[id]) root._members[albumId + ":" + id] = true;
                    else delete root._members[albumId + ":" + id];
                }
                root.revision += 1;
            });
        }
    }

    function dragPost(post, itemId) {
        const out = { remoteId: post.remoteId ? String(post.remoteId) : ViewerSupport.actId(post),
                      tags: post.tags || [], width: post.width, height: post.height };
        if (post.mediaRef) out.mediaRef = post.mediaRef;
        if (post.previewRef) out.previewRef = post.previewRef;
        if (post.rating) out.rating = post.rating;
        if (typeof post.score === "number") out.score = post.score;
        if (typeof post.fileSize === "number") out.fileSize = post.fileSize;
        if (typeof post.postedAt === "number") out.postedAt = post.postedAt;
        if (itemId) out.itemId = itemId;
        return out;
    }

    function loadChoices(posts, cb) {
        AlbumMembershipController.loadChoices(posts, cb);
    }

    function applyChoice(albumId, posts, memberships, cb) {
        AlbumMembershipController.applyChoice(albumId, posts, memberships, function (kind) {
            if (kind !== "noop") {
                root.invalidate();
                Library.refreshAlbums();
            }
            cb(kind);
        });
    }

    function createAlbum(name, cb) {
        const trimmed = name.trim();
        if (!trimmed) { cb({ message: qsTr("Enter a title.") }); return; }
        AlbumsController.createAlbum(trimmed, function (r) {
            if (!r.ok || !r.data || !r.data.id) {
                cb({ message: r.message || qsTr("Album could not be created") });
                return;
            }
            Library.refreshAlbums();
            cb({ id: r.data.id });
        });
    }

    /** Toggle the post in the view's target album. */
    function toggle(viewId, post, cb) {
        const target = root.target(viewId);
        if (!target.id) { cb("noop"); return; }
        loadChoices([post], function (loaded) {
            if (!loaded) { cb("failed"); return; }
            if (!loaded.albums.some(a => a.id === target.id)) {
                // In a safe workspace it may only be hidden: it stays armed for the others.
                if (!Workspace.safeMode)
                    Selection.clearQuickTarget(viewId);
                cb("gone");
                return;
            }
            applyChoice(target.id, [post], loaded.memberships, function (change) {
                if (change === "remove") {
                    Selection.quickAfterRemove(target.id);
                    setInAlbum(target.id, post.remoteId, false);
                    cb("remove");
                    return;
                }
                if (change !== "add") { cb(change === "failed" ? "failed" : "noop"); return; }
                loadChoices([post], function (after) {
                    const row = after ? after.memberships.find(m => m.albumId === target.id) : null;
                    Selection.quickAfterAdd(target.id, row ? row.itemId : "");
                    setInAlbum(target.id, post.remoteId, true);
                    cb("add");
                });
            });
        });
    }

    function undo(cb) {
        const last = Selection.quickTakeUndo();
        if (!last.albumId) { if (cb) cb(false); return; }
        // Not a removal: one the user made before stays open for its own undo.
        AlbumsController.takeBackItem(last.albumId, last.itemId, function (r) {
            if (r.ok) {
                root.invalidate();
                Library.refreshAlbums();
            }
            if (cb) cb(r.ok);
        });
    }
}
