pragma Singleton
import QtQuick
import Panbooru

// Favorite state of posts shown in galleries (port of favorites.svelte.ts).
//
//   Favorites.isFavorite(post)       reactive: re-evaluates when `revision` changes
//   Favorites.itemId(post)           library item id of the favorite, "" when none
//   Favorites.sync(ids)              look up posts (remote ids) not asked about yet
//   Favorites.toggle(post, cb)       cb("add" | "remove" | "failed")
//   Favorites.set(post, on, cb)      force a state; cb("add" | "remove" | "noop" | "failed")
//   Favorites.bulk(posts, cb)        favorite all unless every one is a favorite, then unfavorite
//   signal changed()
//
// A post is identified by `post.remoteId` when present, else `post.id` (remote posts use their
// Gelbooru id as `id`).
QtObject {
    id: root

    property int revision: 0
    property var _items: ({})      // remote id -> library item id
    property var _checked: ({})
    signal changed()

    function keyOf(post) {
        return post.remoteId ? String(post.remoteId) : String(post.id);
    }

    function isFavorite(post) {
        revision;
        return _items[keyOf(post)] !== undefined;
    }

    function itemId(post) {
        revision;
        return _items[keyOf(post)] || "";
    }

    function _bump() {
        revision += 1;
        changed();
    }

    function sync(ids) {
        const fresh = [];
        for (const id of ids) {
            const key = String(id);
            if (!_checked[key]) {
                _checked[key] = true;
                fresh.push(key);
            }
        }
        for (let start = 0; start < fresh.length; start += 200)
            _lookup(fresh.slice(start, start + 200));
    }

    function _lookup(chunk) {
        const query = chunk.map(id => "remoteId=" + Api.encode(id)).join("&");
        Api.callQuiet("GET", "/api/library/favorites/lookup?" + query, undefined, function (r) {
            if (!r.ok) {
                for (const id of chunk)
                    delete root._checked[id];
                return;
            }
            let any = false;
            for (const row of (r.data.favorites || [])) {
                if (root._items[row.remoteId] === undefined) {
                    root._items[row.remoteId] = row.itemId;
                    any = true;
                }
            }
            if (any)
                root._bump();
        });
    }

    /** Forget what is known (after a collection page changed favorites elsewhere). */
    function invalidate() {
        _checked = ({});
        _items = ({});
        _bump();
    }

    function _body(post) {
        const body = { remoteId: keyOf(post), tags: post.tags || [], width: post.width,
                       height: post.height };
        if (post.mediaRef) body.mediaRef = post.mediaRef;
        if (typeof post.score === "number") body.score = post.score;
        if (typeof post.fileSize === "number") body.fileSize = post.fileSize;
        if (typeof post.postedAt === "number") body.postedAt = post.postedAt;
        if (post.rating) body.rating = post.rating;
        return body;
    }

    function set(post, on, cb) {
        const key = keyOf(post);
        const existing = _items[key];
        if (!on) {
            if (existing === undefined) { if (cb) cb("noop"); return; }
            Api.call("DELETE", "/api/library/favorites/" + Api.encode(existing), undefined, function (r) {
                if (!r.ok) { if (cb) cb("failed"); return; }
                delete root._items[key];
                root._bump();
                if (cb) cb("remove");
            });
            return;
        }
        if (existing !== undefined) { if (cb) cb("noop"); return; }
        Api.call("POST", "/api/library/favorites", _body(post), function (r) {
            if (!r.ok) { if (cb) cb("failed"); return; }
            if (r.data && r.data.itemId)
                root._items[key] = r.data.itemId;
            root._bump();
            if (cb) cb("add");
        });
    }

    function toggle(post, cb) {
        set(post, !isFavorite(post), function (result) {
            if (result === "noop") result = "failed";
            if (cb) cb(result);
        });
    }

    /** Spec: favorite everything unless all are favorites already. cb(failedCount) */
    function bulk(posts, cb) {
        const removing = posts.length > 0 && posts.every(p => isFavorite(p));
        let left = posts.length, failed = 0;
        if (left === 0) { if (cb) cb(0); return; }
        for (const post of posts) {
            set(post, !removing, function (result) {
                if (result === "failed") ++failed;
                if (--left === 0 && cb) cb(failed);
            });
        }
    }
}
