pragma Singleton
import QtQuick
import Panbooru

// Shared helpers for the collection pages (albums, album, favorites, saved searches).
// Library posts come from page data: `{id, remoteId, rating, score, postedAt, addedAt, tags: "a b c",
// src, width, height, availability: "ready"|"queued"|"unavailable",
// kind, mediaType}` (see docs/library-shapes.md).
QtObject {
    id: root

    readonly property var sorts: ["Date added", "Newest", "Oldest", "Highest score", "Random"]
    readonly property var albumSorts: ["Recently updated", "Name", "Creation date"]

    function collectionSort(value) {
        return sorts.indexOf(value) >= 0 ? value : "Date added";
    }

    // Slot 0 is the primary, 1..3 the supporting images. `remote` supplies faces for saved
    // searches whose cover is derived from the applied query.
    function fanSlots(cover, remote) {
        const out = [null, null, null, null];
        if (!cover)
            return out;
        if (cover.saved || cover.fallback === null || cover.fallback === undefined) {
            for (let i = 0; i < 4; ++i)
                out[i] = (cover.slots && cover.slots[i]) || null;
            return out;
        }
        const source = cover.fallbackSource === "applied-query" ? (remote || []) : (cover.firstItems || []);
        const seen = {};
        let n = 0;
        for (let i = 0; i < source.length && n < 4; ++i) {
            const it = source[i];
            if (!it || !it.itemId || seen[it.itemId])
                continue;
            seen[it.itemId] = true;
            out[n++] = it;
        }
        return out;
    }

    // The face an album leads with (sidebar rows, album picker): slot 0 of a saved cover, else
    // its first item. Null when it has none.
    function albumFace(album) {
        const cover = album ? album.cover : null;
        if (!cover)
            return null;
        return (cover.saved ? (cover.slots || [])[0] : (cover.firstItems || [])[0]) || null;
    }

    // A cover face is drawn blurred when its post is blacklisted, unless the collections mode is
    // "show" (docs/features/tag-blacklist.md, "Covers").
    // Open choice, pending the owner: Hide mode draws covers blurred too. To draw them plainly in
    // Hide mode, test `=== "blur"` instead.
    function faceBlurred(face) {
        return !!face && face.blacklisted === true && Prefs.blacklistCollectionsMode !== "show";
    }

    // `image://api/...` URL of a cover face, bounded to thumbnail size on the server side. A post
    // that left the library (`available` false) can still have its small cover preview as `src`.
    function faceSource(face) {
        if (!face || !face.src)
            return "";
        return Api.image(face.src.indexOf("?") >= 0 ? face.src : face.src + "?recipe=thumb");
    }

    function thumbSource(post) {
        return Api.image(post.src + "?recipe=thumb");
    }

    function splitTags(s) {
        return s ? String(s).split(" ").filter(t => t.length > 0) : [];
    }

    // Library post -> the post map Gallery and Viewer use (ExplorationPost plus availability).
    function toPost(item) {
        return {
            id: item.id,
            remoteId: item.remoteId,
            addedAt: item.addedAt,
            rating: item.rating,
            score: item.score,
            fileSize: item.fileSize,
            postedAt: item.postedAt,
            width: item.width > 0 ? item.width : 190,
            height: item.height > 0 ? item.height : 190,
            tags: splitTags(item.tags),
            mediaRef: item.mediaRef || ("i:" + item.id),
            kind: item.kind,
            mediaType: item.mediaType,
            availability: item.availability,
            src: item.src,
            // Tag blacklist, Blur mode: drawn blurred until revealed (docs/features/tag-blacklist.md).
            blacklisted: !!item.blacklisted,
            blacklistTag: item.blacklistTag || ""
        };
    }

    // Posts that are visible in a gallery: queued downloads wait until their original exists.
    function galleryPosts(items) {
        const out = [];
        for (let i = 0; i < items.length; ++i)
            if (items[i].availability !== "queued")
                out.push(toPost(items[i]));
        return out;
    }

    function pad(n) { return n < 10 ? "0" + n : String(n); }

    // The favorite/album removals the backend keeps recoverable for 60 s (RemovalsController.removalId).
    function undoRemoval(removalId, cb) {
        RemovalsController.undo(removalId, function (r) { cb(r); });
    }

    function errorText(r, fallback) {
        return (r && r.message) ? r.message : fallback;
    }
}
