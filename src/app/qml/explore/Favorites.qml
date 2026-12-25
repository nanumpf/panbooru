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
//   Favorites.removeItems(ids, cb)   unfavorite library items as one removal; cb(failedCount)
//   signal changed()
//
// A post is identified by `post.remoteId` when present, else by the key of its acted copy
// (ViewerSupport.actId: the bare id on Gelbooru, `<booru>:<id>` elsewhere). Several keys can name one
// item (the same file from several boorus): removing it forgets every one of them.
QtObject {
    id: root

    property int revision: 0
    property var _items: ({})      // post key -> library item id
    property var _checked: ({})
    signal changed()

    function keyOf(post) {
        return post.remoteId ? String(post.remoteId) : ViewerSupport.actId(post);
    }

    function isFavorite(post) {
        revision;
        return _items[keyOf(post)] !== undefined;
    }

    function itemId(post) {
        revision;
        return _items[keyOf(post)] || "";
    }

    /** Forgets every key that names library item `itemId`. */
    function _forgetItem(itemId) {
        for (const key of Object.keys(_items))
            if (_items[key] === itemId)
                delete _items[key];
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
        FavoritesController.lookup(chunk, function (r) {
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

    readonly property Connections _changes: Connections {
        target: FavoritesController
        function onFavoriteChanged(remoteId, itemId, on) {
            if (!remoteId)
                return;
            if (on) {
                root._items[remoteId] = itemId;
                root._recheck.restart();
            } else {
                root._forgetItem(itemId);
            }
            root._checked[remoteId] = true;
            root._bump();
        }
        // Bulk change: look the known posts up again.
        function onFavoritesChanged() {
            const known = Object.keys(root._checked);
            root.invalidate();
            root.sync(known);
        }
    }

    // The file of a new favorite can be another booru's post too, one already looked up as no
    // favorite: those are asked about again, once for several favorites in a row.
    readonly property Timer _recheck: Timer {
        interval: 300
        onTriggered: {
            const others = Object.keys(root._checked).filter(key => root._items[key] === undefined);
            for (const key of others)
                delete root._checked[key];
            root.sync(others);
        }
    }

    /** Forget what is known (after a collection page changed favorites elsewhere). */
    function invalidate() {
        _checked = ({});
        _items = ({});
        _bump();
    }

    function set(post, on, cb) {
        const key = keyOf(post);
        const existing = _items[key];
        if (!on) {
            if (existing === undefined) { if (cb) cb("noop"); return; }
            FavoritesController.remove(existing, function (r) {
                if (!r.ok) { if (cb) cb("failed"); return; }
                root._forgetItem(existing);
                root._bump();
                if (cb) cb("remove");
            });
            return;
        }
        if (existing !== undefined) { if (cb) cb("noop"); return; }
        FavoritesController.add(post, function (r) {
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
        let left = posts.length, failed = 0;
        if (left === 0) { if (cb) cb(0); return; }
        if (posts.every(p => isFavorite(p))) {
            removeItems(posts.map(p => itemId(p)), cb);
            return;
        }
        for (const post of posts) {
            set(post, true, function (result) {
                if (result === "failed") ++failed;
                if (--left === 0 && cb) cb(failed);
            });
        }
    }

    /** Unfavorites library items as one removal, so that one undo restores them all. */
    function removeItems(ids, cb) {
        const unique = Array.from(new Set(ids)); // several posts can be one item
        FavoritesController.removeAll(unique, function (r) {
            const removed = r.ok ? r.data.itemIds : [];
            for (const id of removed)
                root._forgetItem(id);
            if (removed.length > 0)
                root._bump();
            if (cb) cb(unique.length - removed.length);
        });
    }
}
