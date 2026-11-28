pragma Singleton
import QtQuick
import Panbooru

// Album membership helpers and the quick-add target (ports of album-members.svelte.ts,
// quick-album.svelte.ts and the album helpers of selection.svelte.ts). Target state itself is
// kept by the `Selection` singleton (persisted per view).
//
//   QuickAlbum.target(viewId)                 {id, name} or {}
//   QuickAlbum.inAlbum(albumId, postId)       reactive on `revision` (membership of loaded posts)
//   QuickAlbum.sync(albumId, ids)             look up which posts are in the album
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
        Selection.quickRevision;
        return Selection.quickTarget(viewId);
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
            const query = "albumId=" + Api.encode(albumId) + "&"
                + chunk.map(id => "remoteId=" + Api.encode(id)).join("&");
            Api.callQuiet("GET", "/api/library/album-lookup?" + query, undefined, function (r) {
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
        const out = { remoteId: post.remoteId ? String(post.remoteId) : String(post.id),
                      tags: post.tags || [], width: post.width, height: post.height };
        if (post.mediaRef) out.mediaRef = post.mediaRef;
        if (post.rating) out.rating = post.rating;
        if (typeof post.score === "number") out.score = post.score;
        if (typeof post.fileSize === "number") out.fileSize = post.fileSize;
        if (typeof post.postedAt === "number") out.postedAt = post.postedAt;
        if (itemId) out.itemId = itemId;
        return out;
    }

    function loadChoices(posts, cb) {
        Api.callQuiet("GET", "/api/library/albums", undefined, function (list) {
            if (!list.ok) { cb(null); return; }
            const albums = (list.data && list.data.albums) || [];
            const memberships = [];
            let left = posts.length;
            if (left === 0) { cb({ albums: albums, memberships: memberships }); return; }
            for (const post of posts) {
                const query = Selection.membershipQuery(post);
                if (!query) {
                    if (--left === 0) cb({ albums: albums, memberships: memberships });
                    continue;
                }
                Api.callQuiet("GET", "/api/library/albums/membership?" + query, undefined, function (r) {
                    if (r.ok && r.data && r.data.memberships) {
                        for (const row of r.data.memberships)
                            memberships.push(row);
                    }
                    if (--left === 0) cb({ albums: albums, memberships: memberships });
                });
            }
        });
    }

    function applyChoice(albumId, posts, memberships, cb) {
        const plan = Selection.planAlbumChange(albumId, posts.length, memberships);
        if (plan.kind === "noop") { cb("noop"); return; }
        const calls = [];
        if (plan.kind === "remove") {
            for (const itemId of plan.removeItemIds)
                calls.push(["DELETE", "/api/library/albums/" + Api.encode(albumId) + "/items/" + Api.encode(itemId), undefined]);
        } else {
            for (const post of posts)
                calls.push(["POST", "/api/library/albums/" + Api.encode(albumId) + "/items", Selection.membershipPayload(post)]);
        }
        let left = calls.length, bad = false;
        if (left === 0) { cb("noop"); return; }
        for (const call of calls) {
            Api.call(call[0], call[1], call[2], function (r) {
                if (!r.ok) bad = true;
                if (--left === 0) {
                    root.invalidate();
                    Library.refreshAlbums();
                    cb(bad ? "failed" : plan.kind);
                }
            });
        }
    }

    function createAlbum(name, cb) {
        const trimmed = name.trim();
        if (!trimmed) { cb({ message: qsTr("Enter a title.") }); return; }
        Api.call("POST", "/api/library/albums", { name: trimmed }, function (r) {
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
        const target = Selection.quickTarget(viewId);
        if (!target.id) { cb("noop"); return; }
        loadChoices([post], function (loaded) {
            if (!loaded) { cb("failed"); return; }
            if (!loaded.albums.some(a => a.id === target.id)) {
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
        Api.call("DELETE", "/api/library/albums/" + Api.encode(last.albumId) + "/items/" + Api.encode(last.itemId),
                 undefined, function (r) {
            if (r.ok) {
                root.invalidate();
                Library.refreshAlbums();
            }
            if (cb) cb(r.ok);
        });
    }
}
