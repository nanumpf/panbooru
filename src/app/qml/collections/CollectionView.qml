import QtQuick
import QtQuick.Layouts
import Panbooru

// Shared body of the Album and Favorites pages: an opaque floating header (page title over the
// Explore SearchRow without save-search; hides while scrolling down, returns on scrolling up),
// local-library search (query, sort, tag suggestions), the Gallery over the library posts,
// selection actions (album, favorite, download, remove with undo) and the Viewer overlay.
//
//   CollectionView { kind: "album"; albumId: "..."; route: page.params }
//   CollectionView { kind: "favorites"; route: page.params }
//
// Each search is a page in the Router: `route.search` ({query, sort, seed, rating, media}) is the
// applied search, a new search is Router.go() to the same page with the new one, and
// Shell.back()/forward() step through searches as they do through Explore queries.
//
// Data comes from a CollectionController (album contents or favorites, with query and sort);
// see docs/library-shapes.md for the post shape.
FocusScope {
    id: view

    property string kind: "favorites"       // "album" | "favorites"
    property string albumId: ""
    property var route: ({})                // this page's Router params

    property var album: null
    property var items: []                  // raw library posts from the server
    property var posts: []                  // gallery posts (queued downloads hidden)
    property string query: ""               // applied query
    property string sort: "Date added"      // applied sort
    property real seed: 0                   // the applied Random order; 0 for the other sorts
    // Applied rating / media filters. The library search takes only a query and a sort, so these
    // filter the loaded items locally (empty = everything).
    property var ratingFilter: []
    property var mediaFilter: []
    property string explanation: ""
    property bool searched: false
    property bool loading: true
    property string errorText: ""
    property string errorCode: ""
    property string actionError: ""
    property int viewerIndex: -1
    // Tag blacklist: posts shown with Show on this page (id -> true). Kept until the page is left.
    property var revealed: ({})

    readonly property bool isAlbum: kind === "album"
    readonly property string heading: isAlbum ? (album ? album.name : "") : qsTr("Favorites")
    readonly property string selectionKey: isAlbum ? "album:" + albumId : "favorites"
    readonly property var orderedIds: posts.map(p => p.id)
    readonly property bool selecting: Selection.revision >= 0 && Selection.snapshot(selectionKey).active
    readonly property int selectedCount: Selection.revision >= 0 ? Selection.selectedIds(selectionKey, orderedIds).length : 0
    // Posts the filters let through whose original is still on its way.
    readonly property bool hasQueued: filtered(items).some(i => i.availability === "queued")
    property int _requestSeq: 0
    property bool _fromTop: false           // the search being loaded starts at its first posts

    // ---- data ----
    CollectionController {
        id: store
        kind: view.kind
        albumId: view.albumId
        blacklistMode: Prefs.blacklistCollectionsMode
        // Not the view's own onAlbumIdChanged: that can run before this binding has updated, and
        // the load would then ask for the previous (or no) album.
        onAlbumIdChanged: view.showAlbum()
        onContentChanged: view.reload()
        // Patched in place, no reload: removed rows go, updated rows (an original arrived) swap.
        onPostsRemoved: ids => view.dropLocal(ids)
        onPostsUpdated: rows => view.replaceLocal(rows)
        onPostsAdded: rows => view.addLocal(rows)
    }

    function load(applyQuery, applySort) {
        if (applyQuery !== undefined) query = applyQuery;
        if (applySort !== undefined) sort = CollectionData.collectionSort(applySort);
        const seq = ++_requestSeq;
        loading = items.length === 0;
        store.load(query, sort, function (r) {
            if (seq !== view._requestSeq)
                return;
            view.loading = false;
            if (!r.ok) {
                view.errorText = r.message || qsTr("Could not load this collection");
                view.errorCode = r.code || "";
                return;
            }
            view.errorText = "";
            view.errorCode = "";
            const p = r.data || {};
            if (view.isAlbum)
                view.album = p.album || null;
            view.items = p.items || [];
            view.explanation = p.explanation || "";
            view.searched = !!p.searched;
            const fromTop = view._fromTop && gallery.item;
            view._fromTop = false;
            if (fromTop)
                gallery.item.startOver();
            view.posts = view.filtered(CollectionData.galleryPosts(view.items));
            if (fromTop)
                gallery.item.scrollToTop();
        }, seed);
    }

    readonly property var ratingNames: ({ g: "General", s: "Sensitive", q: "Questionable", e: "Explicit" })
    function ratingOf(post) {
        const r = String(post.rating || "").toLowerCase();
        if (r === "safe")
            return "General";
        return ratingNames[r.charAt(0)] || "";
    }
    function mediaOf(post) {
        if (post.kind === "video")
            return "Videos";
        if (post.kind === "animated" || MediaLogic.isAnimatedMedia(post.mediaType || ""))
            return "Animated images";
        return "Images";
    }
    function filtered(list) {
        const rating = ratingFilter.length > 0 && ratingFilter.length < 4 ? ratingFilter : null;
        const media = mediaFilter.length > 0 && mediaFilter.length < 3 ? mediaFilter : null;
        if (!rating && !media)
            return list;
        return list.filter(p => (!rating || rating.indexOf(view.ratingOf(p)) >= 0)
                                && (!media || media.indexOf(view.mediaOf(p)) >= 0));
    }

    function reload() { load(); }

    // ---- search history (Router) ----
    readonly property string routePage: isAlbum ? "album" : "favorites"

    function searchState() {
        return { query: query, sort: sort, seed: seed, rating: ratingFilter.slice(), media: mediaFilter.slice() };
    }
    function routeSearch() {
        const s = (route && route.search) || {};
        return { query: s.query || "", sort: CollectionData.collectionSort(s.sort), seed: s.seed || 0,
                 rating: (s.rating || []).slice(), media: (s.media || []).slice() };
    }
    function sameSearch(a, b) {
        return JSON.stringify(a) === JSON.stringify(b);
    }

    /** Show the search the route names (back/forward, opening the page). */
    function applyRoute(force) {
        if (Router.page !== routePage)
            return;
        if (isAlbum && (!albumId || (Router.params.id || Router.params.section) !== albumId))
            return;
        const next = routeSearch();
        if (!force && sameSearch(next, searchState()))
            return;
        suggestions = [];
        Selection.exit(selectionKey);
        if (viewerIndex >= 0)
            closeViewer();
        ratingFilter = next.rating;
        mediaFilter = next.media;
        // Back and forward stay with the post that was in view.
        _fromTop = !Router.returned;
        seed = next.seed;
        load(next.query, next.sort);
    }
    onRouteChanged: applyRoute(false)

    /** Another album: start over with its posts. */
    function showAlbum() {
        if (!isAlbum || !albumId)
            return;
        items = [];
        posts = [];
        album = null;
        revealed = ({});
        applyRoute(true);
    }

    function reveal(id) {
        const next = Object.assign({}, revealed);
        next[id] = true;
        revealed = next;
    }
    Component.onCompleted: { syncSearchRow(); applyRoute(true); }
    Component.onDestruction: Layers.remove(view)

    // No Library.libraryChanged reload: every change to this collection reaches `store` as a
    // patch (postsRemoved/postsUpdated/postsAdded) or as contentChanged.

    // ---- suggestions ----
    property var suggestions: []
    property int _suggestSeq: 0

    // `term`: the tag at the caret without its `-`, `{` or `~` (SearchRow.queryEdited).
    function suggest(text, term) {
        const pattern = term || "";
        if (pattern.length < 2 || text.length === 0) {
            suggestions = [];
            return;
        }
        const seq = ++_suggestSeq;
        store.suggest(pattern, function (r) {
            if (seq !== view._suggestSeq || !r.ok)
                return;
            view.suggestions = (r.data && r.data.suggestions) || [];
        });
    }

    /** A new search: a history entry, like a query in Explore. The same search again reloads; in
        Random order every search is a new one, with a new sequence. */
    function search(text, nextSort, nextRating, nextMedia) {
        const order = CollectionData.collectionSort(nextSort !== undefined ? nextSort : sort);
        const next = {
            query: text.trim() === "" ? "" : text,
            sort: order,
            seed: order === "Random" ? store.newSeed(seed) : 0,
            rating: (nextRating !== undefined ? nextRating || [] : ratingFilter).slice(),
            media: (nextMedia !== undefined ? nextMedia || [] : mediaFilter).slice()
        };
        suggestions = [];
        Selection.exit(selectionKey);
        if (sameSearch(next, searchState())) {
            load();
            return;
        }
        Router.go(routePage, Object.assign({}, Router.params, { search: next }));
    }

    // ---- removal ----
    function dropLocal(ids) {
        const gone = {};
        ids.forEach(id => gone[id] = true);
        const before = items.length;
        items = items.filter(i => !gone[i.id]);
        const removed = before - items.length;
        if (removed === 0)
            return; // already gone (the view removed it itself before the backend said so)
        posts = posts.filter(p => !gone[p.id]);
        Selection.forgetIds(selectionKey, ids);
        if (isAlbum && album)
            album = Object.assign({}, album, { itemCount: Math.max(0, album.itemCount - removed) });
    }

    function replaceLocal(rows) {
        const byId = {};
        rows.forEach(r => byId[r.id] = r);
        let changed = false;
        const next = items.map(i => {
            if (!byId[i.id])
                return i;
            changed = true;
            return byId[i.id];
        });
        if (!changed)
            return; // not in this view
        items = next;
        posts = filtered(CollectionData.galleryPosts(items));
    }

    /// A post was just added. With no query and the "Date added" sort it goes first (filters
    /// still apply); any other query or sort decides its place on the backend, so reload.
    function addLocal(rows) {
        if (query.trim() !== "" || sort !== "Date added" || items.length === 0) {
            reload();
            return;
        }
        const fresh = {};
        rows.forEach(r => fresh[r.id] = true);
        const added = rows.filter(r => !items.some(i => i.id === r.id)).length;
        items = rows.concat(items.filter(i => !fresh[i.id]));
        posts = filtered(CollectionData.galleryPosts(rows)).concat(posts.filter(p => !fresh[p.id]));
        if (isAlbum && album && added > 0)
            album = Object.assign({}, album, { itemCount: album.itemCount + added });
    }

    function offerUndo(count) {
        RemovalsController.refresh(function (removal) {
            Library.offerUndo(count === 0 ? qsTr("Removed from Favorites")
                              : count === 1 ? qsTr("Removed 1 image") : qsTr("Removed %1 images").arg(count),
                              removal);
        });
    }

    function removeIds(ids) {
        if (ids.length === 0)
            return;
        actionError = "";
        store.removeItems(ids, function (r) {
            const done = r.ok ? r.data.itemIds : [];
            if (done.length < ids.length)
                view.actionError = qsTr("Post could not be removed");
            if (done.length === 0)
                return;
            view.dropLocal(done);
            view.offerUndo(done.length);
            Library.refreshAlbums();
        });
    }

    // The viewer removed its current post itself.
    function viewerRemoved(id) {
        dropLocal([id]);
        offerUndo(1);
        Library.refreshAlbums();
    }

    function removeSelection() {
        removeIds(Selection.selectedIds(selectionKey, orderedIds));
    }

    // ---- viewer ----
    function openViewer(i) {
        const p = posts[i];
        if (!p || p.availability !== "ready")
            return;
        viewerIndex = i;
    }

    function startSlideshow(i) {
        if (viewer)
            return;
        openViewer(i);
        if (viewerLoader.item)
            viewerLoader.item.startSlideshow();
    }

    readonly property Item galleryItem: gallery.item
    // Keep the gallery on the viewer's post so the close morph lands on a visible tile.
    onViewerIndexChanged: {
        if (viewerIndex >= 0 && gallery.item)
            gallery.item.scrollToIndex(Math.min(viewerIndex, posts.length - 1));
    }

    function closeViewer() {
        const i = viewerIndex;
        viewerIndex = -1;
        if (i >= 0 && gallery.item) gallery.item.scrollToIndex(Math.min(i, posts.length - 1));
    }

    function viewerTag(tag, mode, anchor) {
        if (mode === "branch") {
            // Not a view's tag: the new view searches the default booru.
            const id = Workspace.newView(tag, true);
            if (id)
                Toasts.show(qsTr("Opened in background"), { id: "opened-in-background",
                    anchorItem: anchor || null,
                    action: { label: qsTr("Open"), run: function () { Shell.activateView(id); } } });
            return;
        }
        const next = mode === "append" && query.trim() !== "" ? query.trim() + " " + tag + " " : tag + " ";
        closeViewer();
        search(next);
        headerHidden = false;
        Qt.callLater(function () { searchRow.focusEnd(); });
    }

    // The search row's draft follows the applied query and sort.
    function syncSearchRow() {
        searchRow.reset(query, { rating: ratingFilter, media: mediaFilter, sort: sort });
    }
    onQueryChanged: syncSearchRow()
    onSortChanged: syncSearchRow()
    onRatingFilterChanged: syncSearchRow()
    onMediaFilterChanged: syncSearchRow()

    // ---- keys ----
    Keys.onPressed: event => {
        if (!viewer && Shortcuts.matches(event, "remove") && selecting) {
            removeSelection();
            event.accepted = true;
        }
    }

    // Edit-menu actions (select all, deselect, remove).
    Connections {
        target: Shortcuts
        enabled: view.visible && view.viewerIndex < 0
        function onTriggered(id) {
            if (id === "select-all" && gallery.item) gallery.item.toggleSelectAll();
            else if (id === "deselect" && view.selecting) Selection.deselectAll(view.selectionKey);
            else if (id === "remove" && view.selecting) view.removeSelection();
        }
    }

    readonly property bool viewer: viewerIndex >= 0

    // ---- scrolling ----
    property bool headerHidden: false
    readonly property bool headerLocked: searchRow.fieldFocused || searchRow.menuOpen || selecting
    onHeaderLockedChanged: if (headerLocked) headerHidden = false

    // Direction comes from dy (the raw contentY change): top is measured from originY, which
    // jumps when rows above the view are laid out while scrolling up.
    function onScrolled(top, dy) {
        if (viewer)
            return;
        if (headerLocked || top <= 100)
            headerHidden = false;
        else if (dy !== 0)
            headerHidden = dy > 0;
    }

    // Selection mode is a layer: Escape leaves it after any open popover.
    onSelectingChanged: {
        if (selecting)
            Layers.push(view, function () { Selection.exit(view.selectionKey); });
        else
            Layers.remove(view);
    }

    // ---- layout ----
    Loader {
        id: gallery
        anchors.fill: parent
        sourceComponent: galleryComponent
        onLoaded: item.forceActiveFocus()
    }

    Component {
        id: showGeneralButton
        PbButton {
            objectName: "showGeneral"
            text: qsTr("Show General")
            onClicked: searchRow.showGeneral()
        }
    }

    Component {
        id: galleryComponent
        Gallery {
            posts: view.posts
            source: view.kind
            albumId: view.albumId
            selectionKey: view.selectionKey
            loading: view.loading
            exhausted: true
            errorText: view.errorText
            headerHeight: headerBlock.height
            removable: true
            revealed: view.revealed
            onRevealRequested: id => view.reveal(id)
            emptyText: view.emptyText
            emptyAction: view.safeFilterEmpty ? showGeneralButton : null
            onOpenPost: i => view.openViewer(i)
            onSlideshowRequested: i => view.startSlideshow(i)
            onRetry: view.reload()
            onScrolled: (top, dy) => view.onScrolled(top, dy)
            onPostsRemoved: ids => view.galleryRemoved(ids)
            onRemoveRequested: ids => view.removeIds(ids)
            onNotify: message => view.actionError = message
        }
    }

    // Title and search row: opaque so the gallery scrolls out of sight underneath.
    Rectangle {
        id: headerBlock
        width: view.width
        height: headerColumn.implicitHeight + headerColumn.y + 14
        y: view.headerHidden && !view.selecting ? -(height + 4) : 0
        z: 5
        color: Theme.background
        visible: !notFound.visible
        Behavior on y { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

        ColumnLayout {
            id: headerColumn
            x: Shell.pageMargin
            y: Shell.compact ? 8 : 15   // the title is centred on the back / forward pill
            width: parent.width - 2 * x
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(34, Theme.touchTarget)
                Layout.leftMargin: Shell.titleInset
                spacing: Shell.compact ? 8 : 5
                MenuButton {}
                Text {
                    objectName: "pageTitle"
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: view.heading
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: 22
                    font.weight: Font.Medium
                    font.family: Theme.fontFamily
                    Accessible.role: Accessible.Heading
                }
                // "Show in safe mode" toggle: only outside a safe workspace (the backend refuses
                // marking there, and a safe workspace must not hint at unmarked albums).
                IconButton {
                    id: safeToggle
                    visible: view.isAlbum && view.album !== null && !Workspace.safeMode
                    iconName: "shield"
                    label: qsTr("Show in safe mode")
                    checkable: true
                    checked: !!(view.album && view.album.showInSafeMode)
                    Accessible.role: Accessible.CheckBox
                    Accessible.checkable: true
                    Accessible.checked: checked
                    onToggled: view.setShownInSafeMode(checked)
                }
                PbButton {
                    visible: view.isAlbum && view.album !== null && !Shell.compact
                    text: qsTr("Delete album")
                    variant: "quiet"
                    iconName: "trash"
                    onClicked: confirmDelete.open()
                }
                IconButton {
                    visible: view.isAlbum && view.album !== null && Shell.compact
                    iconName: "trash"
                    label: qsTr("Delete album")
                    onClicked: confirmDelete.open()
                }
            }

            SearchRow {
                id: searchRow
                objectName: "collectionSearch"
                viewKey: view.selectionKey
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                showSaveSearch: false
                showMenuButton: false
                showDates: false
                // Rating and media filter the loaded items locally; posted dates stay off.
                sorts: CollectionData.sorts
                suggestions: view.suggestions
                selecting: view.selecting
                selectedCount: view.selectedCount
                allQuery: view.galleryItem ? view.galleryItem.selection.allQuery
                                             && view.galleryItem.selection.excluded === 0 : false
                removable: true
                // Everything is loaded: the count is what the gallery shows.
                resultTotal: view.loading || view.errorText !== "" ? -1 : view.posts.length

                localSyntax: true
                categoryLookup: (names, done) => store.tagCategories(names, function (r) {
                    done(r.ok && r.data ? r.data.categories : null);
                })
                onQueryEdited: (value, term) => view.suggest(value, term)
                onSearch: (text, filters) => view.search(text, filters.sort, filters.rating, filters.media)
                onFocusReleased: if (gallery.item) gallery.item.forceActiveFocus()
                onExitSelection: Selection.exit(view.selectionKey)
                onSelectAllRequested: if (gallery.item) gallery.item.toggleSelectAll()
                onDeselectRequested: Selection.deselectAll(view.selectionKey)
                onAlbumRequested: anchor => { if (gallery.item) gallery.item.bulkAlbum(anchor); }
                onFavoriteRequested: if (gallery.item) gallery.item.bulkFavorite()
                onDownloadRequested: if (gallery.item) gallery.item.bulkDownload()
                onMoreRequested: anchor => { if (gallery.item) gallery.item.selectionMenu(anchor); }
                onRemoveRequested: view.removeSelection()
            }

            Text {
                textFormat: Text.PlainText
                visible: view.actionError.length > 0
                Layout.fillWidth: true
                text: view.actionError
                wrapMode: Text.Wrap
                color: Theme.danger
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            Text {
                textFormat: Text.PlainText
                visible: view.explanation.length > 0
                Layout.fillWidth: true
                text: view.explanation
                wrapMode: Text.Wrap
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
        }
    }

    // The gallery unfavorited posts itself (tile heart, bulk favorite in Favorites): `ids` are the
    // posts that left the collection, empty when unknown (reload).
    function galleryRemoved(ids) {
        if (ids.length === 0) {
            reload();
            offerUndo(0);
            return;
        }
        dropLocal(ids);
        offerUndo(ids.length);
        Library.refreshAlbums();
    }

    function setShownInSafeMode(show) {
        const id = albumId;
        AlbumsController.setShowInSafeMode(id, show, function (r) {
            if (r.ok && view.albumId === id && r.data && r.data.id === id)
                view.album = r.data;
            else if (!r.ok)
                Toasts.show(r.message || qsTr("Album could not be updated"), { tone: "info" });
            // Re-sync the toggle with the album (a refused toggle flips back).
            safeToggle.checked = Qt.binding(function () { return !!(view.album && view.album.showInSafeMode); });
        });
    }

    // In a safe workspace only General posts exist; the view's own rating filter is intersected
    // with that, never rewritten (docs/SAFE-MODE-PLAN.md rule 7).
    readonly property bool safeFilterEmpty: Workspace.safeMode && ratingFilter.length > 0
                                            && ratingFilter.length < 4
                                            && ratingFilter.indexOf("General") < 0

    readonly property string emptyText: {
        if (loading || errorText !== "")
            return "";
        if (safeFilterEmpty)
            return qsTr("This filter has no General ratings, and this is a safe workspace.");
        if (explanation !== "")
            return "";
        if (searched && query.trim() !== "")
            return qsTr("No results");
        if (items.length > 0)
            return hasQueued ? qsTr("Images appear here after they download.") : qsTr("No results");
        return isAlbum ? qsTr("No posts in this album.") : qsTr("No favorites yet");
    }

    ConfirmDialog {
        id: confirmDelete
        title: qsTr("Delete this album?")
        message: qsTr("You can undo this for a minute. After that, posts that belong to no other album and are not favorites are removed from the library.")
                 + (Workspace.safeMode ? " " + qsTr("Posts in it that aren't shown in safe mode are removed too.") : "")
        confirmText: qsTr("Delete album")
        danger: true
        onAccepted: {
            AlbumsController.remove(view.albumId, function (r) {
                if (!r.ok) {
                    Toasts.show(r.message || qsTr("Album could not be deleted"), { tone: "info" });
                    return;
                }
                Library.refresh();
                Library.libraryChanged();
                Library.refreshRemoval(function (removal) {
                    if (removal) Library.offerUndo(qsTr("Album deleted"), removal);
                });
                if (!Router.drop())
                    Router.go("albums");
                else if (Router.page === "album")
                    Router.go("albums");
            });
        }
    }

    // Not found / error full-page state.
    EmptyState {
        id: notFound
        anchors.fill: parent
        visible: view.errorCode === "NOT_FOUND" || view.errorCode === "NOT_AUTHORIZED"
        iconName: "book-image"
        title: qsTr("Album not found")
        PbButton { text: qsTr("Back to albums"); variant: "primary"; onClicked: Router.go("albums") }
    }

    // Viewer overlay
    Loader {
        id: viewerLoader
        // Covers the whole window (sidebar included), like the web client's fixed viewer.
        parent: Shell.viewerHost ? Shell.viewerHost : view
        anchors.fill: parent
        // Also once the last post is gone: the viewer then closes itself, after its removal.
        active: view.viewerIndex >= 0
        sourceComponent: Viewer {
            gallery: view.galleryItem
            keyForward: [view]
            posts: view.posts
            // Not kept inside the list: when the last post leaves it, the viewer picks the next one.
            index: view.viewerIndex
            source: view.kind
            albumId: view.albumId
            viewKey: view.selectionKey
            revealed: view.revealed
            focus: true
            onIndexMoved: i => view.viewerIndex = i
            onCloseRequested: view.closeViewer()
            onRemoved: id => view.viewerRemoved(id)
            onTagActivated: (tag, mode, anchor) => view.viewerTag(tag, mode, anchor)
            Component.onCompleted: forceActiveFocus()
        }
    }
}
