import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// Justified gallery shared by exploration, Favorites and albums (docs/WORK-PACKAGES.md contract).
//
// Properties: posts (array of post maps), source ("gelbooru" | "favorites" | "album"), albumId,
//   selectionKey (view or album id owning the selection), viewId (view that may hold a target
//   album; defaults to selectionKey), loading, exhausted, errorText, emptyText (shown instead of
//   the grid when there are no posts and nothing is loading), emptyAction (under it), rowHeight,
//   header (Component shown above the rows), headerHeight (blank space above the rows for an
//   overlay, e.g. the floating search row), scope (applied query map for whole-query selection, see
//   Selection.selectLoaded),
//   lastViewedId (tile that gets the last-viewed badge), progressTracking (an album is armed: the
//   menu offers "Mark reviewed up to here"), frontierIndex (0-based index of the last reviewed
//   post, -1 for none: that tile gets the "Reviewed up to here" badge), showBoorus (Multi-Booru:
//   every tile shows the icons of the boorus that have its post), scrollTop (read-only),
//   revealed (map id -> true: blacklisted posts shown with Show on this page; others with
//   `blacklisted` are drawn blurred, docs/features/tag-blacklist.md).
// Signals: openPost(index), loadMore(), retry(), postsRemoved(ids), albumAdded(post) (the tile's
//   album button added it to the armed album: counts as reviewed; selection clicks do not),
//   progressRequested(post), removeRequested(ids), revealRequested(id) (a blurred tile's Show), scrolled(scrollTop, dy) (dy: how far it
//   scrolled; 0 when a relayout moved scrollTop).
// Functions: scrollToIndex(i), captureAnchor() -> {id, offset}|null, restoreAnchor(a), tileItem(id),
//   tileRect(id) -> {left, top, width, height} in this item's coordinates (viewer morph origin),
//   toggleSelectAll(), deselectAll(), exitSelection(), bulkAlbum(anchor), bulkFavorite(),
//   bulkDownload(), openAlbumPicker(post, anchor), toggleFavorite(post), downloadPost(post),
//   startSlideshow() (P), selectedPosts(), updatePosts(posts) (shown posts changed in place: a Multi-Booru tile gained a
//   copy; `posts` alone does not say so), startOver() (the next `posts` replace what is shown even
//   if they look like the same list: another view).
// Post ids here are the tiles' own (`post.id`); what reaches a booru or the library uses
// ViewerSupport.actId(post), the copy the tile acts on.
Item {
    id: root

    // Whole-query favorite add/remove runs as a background import.
    ImportsController {
        id: bulkImport
        onStarted: Library.refresh()
        onStartFailed: root.notify(qsTr("Favorites could not be updated."))
    }

    property var posts: []
    property string source: "gelbooru"
    property string albumId: ""
    property string selectionKey: ""
    property string viewId: ""
    property bool loading: false
    property bool exhausted: false
    property string errorText: ""
    property string emptyText: ""
    /// Shown under emptyText: a button that leads out of the empty state.
    property Component emptyAction: null
    property int rowHeight: Prefs.rowHeight
    property Component header: null
    property real headerHeight: 0
    property var scope: ({})
    property string lastViewedId: ""
    property bool progressTracking: false
    property int frontierIndex: -1
    property bool showBoorus: false
    property real sidePadding: 26
    property bool dragEnabled: true
    property bool removable: false          // album/Favorites galleries offer Remove
    property var revealed: ({})
    /// Ids of the posts marked `blacklisted` (library posts in Blur mode), looked up per tile.
    readonly property var _blacklistedIds: {
        const out = {};
        for (const p of posts)
            if (p && p.blacklisted)
                out[p.id] = true;
        return out;
    }
    property real preloadDistance: 2800
    readonly property bool library: source !== "gelbooru"
    readonly property bool favoritesScope: source === "favorites"
    readonly property string quickViewId: viewId !== "" ? viewId : selectionKey
    readonly property real scrollTop: list.contentY
    readonly property alias contentY: list.contentY
    readonly property alias flick: list
    readonly property alias rows: rowsModel
    readonly property int rowCount: rowsModel.count
    readonly property var selection: Selection.revision >= 0 ? Selection.snapshot(selectionKey) : ({})
    readonly property bool selecting: selection.active
    readonly property int selectedCount: Selection.revision >= 0 ? selectedPosts().length : 0
    property alias picker: albumPicker

    signal openPost(int index)
    /// Open that post and start a slideshow there.
    signal slideshowRequested(int index)
    signal loadMore()
    signal retry()
    signal postsRemoved(var ids)
    signal albumAdded(var post)
    signal progressRequested(var post)
    signal removeRequested(var ids)
    signal revealRequested(string id)
    signal scrolled(real top, real dy)
    property real _lastContentY: 0
    signal notify(string message)
    /// A whole-query selection of a Gelbooru view asked to download (the download sheet).
    signal downloadSheetRequested(var body, string name, var posts)

    readonly property real layoutWidth: Math.max(320, width - 2 * sidePadding)
    property bool _laidOut: false
    property int _appliedCount: 0
    property string _appliedFirst: ""
    property string _appliedLast: ""
    property var _appliedIds: []            // library galleries: see _continues

    JustifiedRowsModel {
        id: rowsModel
    }

    /// The boorus that have a post, as {id, name, icon}: the one whose copy the tile acts on first.
    function _boorusOf(post) {
        BoorusController.boorus; // a renamed booru or a new icon
        const ids = [ViewerLogic.externalBooru(post)];
        for (const copy of post.copies || [])
            if (ids.indexOf(copy.booru) < 0)
                ids.push(copy.booru);
        return ids.map(id => {
            const entry = BoorusController.entry(id);
            return { id: id, name: entry.name || id, icon: entry.icon || "" };
        });
    }

    // ---- layout ----

    // Follows a drag of the sidebar edge or the size slider frame by frame: the tiles keep their
    // posts and only move (GalleryTiles), and several changes before a frame lay out once.
    onLayoutWidthChanged: if (_laidOut) tiles.requestLayout()
    onRowHeightChanged: if (_laidOut) tiles.requestLayout()

    property bool _relayouting: false
    /// What stays in place while the grid is resized: {id, line, offset}, the post at the anchor
    /// line and where in its row the line is (0-1), or how far above the row (px). Kept until the
    /// gallery scrolls, so a drag back and forth ends where it began.
    property var _resizeAnchor: null

    /// Lays out at the current width and row height; GalleryTiles asks for it once per frame.
    function _relayout() {
        if (rowsModel.containerWidth === layoutWidth && rowsModel.targetHeight === rowHeight)
            return;
        if (!_resizeAnchor) {
            const a = captureAnchor();
            if (a) {
                const height = rowsModel.tileRect(a.id).height;
                _resizeAnchor = { id: a.id, line: a.offset < 0 && height > 0 ? -a.offset / height : 0,
                                  offset: Math.max(0, a.offset) };
            }
        }
        _relayouting = true;
        const at = _resizeAnchor;
        rowsModel.setGeometry(layoutWidth, rowHeight, at ? at.id : "");
        if (at)
            _scrollToAnchor({ id: at.id, offset: at.offset - at.line * rowsModel.tileRect(at.id).height });
        _relayouting = false;
    }

    /// Whether `list` is what is shown, perhaps with more posts after it. A feed only grows at its
    /// end, so its ends say so; a collection can be put in another order between them.
    function _continues(list) {
        return _appliedCount > 0 && list.length >= _appliedCount && list[0].id === _appliedFirst
            && list[_appliedCount - 1].id === _appliedLast
            && (!library || _appliedIds.every((id, i) => list[i].id === id));
    }

    function _syncPosts() {
        const list = posts || [];
        const n = list.length;
        let fresh = list;       // the posts that are new here
        _laidOut = true;
        if (n === 0) {
            if (_appliedCount > 0)
                rowsModel.clear();
            _resizeAnchor = null;
        } else if (_continues(list)) {
            fresh = list.slice(_appliedCount);
            if (fresh.length > 0)
                rowsModel.appendPosts(fresh);
        } else {
            const anchor = _appliedCount > 0 ? captureAnchor() : null;
            // New posts take the current geometry, not one a relayout has yet to apply.
            rowsModel.setGeometry(layoutWidth, rowHeight);
            rowsModel.posts = list;
            _resizeAnchor = null;
            if (anchor)
                restoreAnchor(anchor);
        }
        if (loading && n > _appliedCount)
            _checkWhenLoaded = true;
        _appliedCount = n;
        _appliedFirst = n > 0 ? list[0].id : "";
        _appliedLast = n > 0 ? list[n - 1].id : "";
        _appliedIds = library ? orderedIds() : [];
        if (n > 0 && selection.allQuery)
            Selection.adoptLoaded(selectionKey, orderedIds());
        // A feed grows by pages, but a restored one comes whole, as a collection does.
        if (n > 0)
            Favorites.sync(library ? list.map(p => Favorites.keyOf(p)) : ViewerSupport.actIds(fresh));
        _checkPreload();
    }

    function updatePosts(changed) {
        rowsModel.updatePosts(changed);
        if (source === "gelbooru")
            Favorites.sync(ViewerSupport.actIds(changed));
    }

    function startOver() {
        _appliedFirst = "";
    }

    onPostsChanged: _syncPosts()
    Component.onCompleted: _syncPosts()

    // Favorites of the visible posts for gelbooru results are looked up in batches as they load.
    function orderedIds() {
        return (posts || []).map(p => p.id);
    }

    function _postById(id) {
        const i = rowsModel.indexOfId(id);
        return i >= 0 ? rowsModel.postAt(i) : null;
    }

    // ---- scroll anchoring ----

    function captureAnchor() {
        const anchor = rowsModel.anchorFor(list.contentY - tiles.y);
        if (anchor.id !== "")
            return anchor;
        // Below the last row: hold on to that one.
        const last = rowsModel.postAt(rowsModel.postCount - 1);
        if (!last.id)
            return null;
        const top = rowsModel.tileRect(last.id).y + tiles.y;
        return { id: last.id, offset: top - list.contentY - rowsModel.anchorInset };
    }

    function _scrollToAnchor(anchor) {
        const y = rowsModel.contentYForAnchor(anchor.id, anchor.offset);
        if (isNaN(y))
            return false;
        _scrollTo(y + tiles.y);
        return true;
    }

    function _scrollTo(y) {
        list.contentY = Math.max(0, Math.min(list.contentHeight - list.height, y));
    }

    function restoreAnchor(anchor) {
        if (!anchor || !anchor.id)
            return false;
        tiles.layoutNow();
        return _scrollToAnchor(anchor);
    }

    function scrollToTop() {
        list.contentY = 0;
    }

    /// Centers the post's row, unless all of it is in view.
    function scrollToIndex(index) {
        tiles.layoutNow();
        const post = rowsModel.postAt(index);
        if (!post.id)
            return;
        const r = rowsModel.tileRect(post.id);
        const top = r.y + tiles.y;
        if (top >= list.contentY && top + r.height <= list.contentY + list.height)
            return;
        _scrollTo(top + (r.height - list.height) / 2);
    }

    function tileItem(id) {
        const index = rowsModel.indexOfId(id);
        if (index < 0)
            return null;
        tiles.layoutNow();
        return tiles.tileFor(index);
    }

    /// Whether any part of the post's tile is inside the visible part of the gallery.
    function postVisible(id) {
        const r = tileRect(id);
        return r !== null && r.top + r.height > root.headerHeight && r.top < root.height;
    }

    function tileRect(id) {
        const r = rowsModel.tileRect(id);
        if (r.width <= 0)
            return null;
        return { left: root.sidePadding + r.x, top: tiles.y + r.y - list.contentY,
                 width: r.width, height: r.height };
    }

    // ---- infinite scroll ----

    function _checkPreload() {
        if (loading || exhausted || errorText !== "" || rowsModel.postCount === 0)
            return;
        const remaining = list.contentHeight - (list.contentY + list.height);
        if (remaining < preloadDistance)
            loadMore();
    }

    /// Posts came while `loading` held the check back. Their height need not change (they can fit
    /// into the unfinished last row), so the end of the loading checks again, once they are laid
    /// out. A load that brought no posts is not followed by another.
    property bool _checkWhenLoaded: false
    onLoadingChanged: if (!loading && _checkWhenLoaded) Qt.callLater(_checkLoaded)

    function _checkLoaded() {
        if (loading)
            return;
        _checkWhenLoaded = false;
        _checkPreload();
    }

    // ---- selection ----

    function toggleSelectAll() {
        Selection.selectLoaded(selectionKey, orderedIds(), scope);
    }

    function deselectAll() {
        Selection.deselectAll(selectionKey);
    }

    function exitSelection() {
        picker.closeExplicit();
        Selection.exit(selectionKey);
    }

    function selectedPosts() {
        const ids = Selection.selectedIds(selectionKey, orderedIds());
        const out = [];
        for (const id of ids) {
            const post = _postById(id);
            if (post)
                out.push(post);
        }
        return out;
    }

    function _dragPost(post) {
        return QuickAlbum.dragPost(post, library ? (post.remoteId ? "" : post.id) : Favorites.itemId(post));
    }

    function dragPayload(post) {
        const ids = Selection.carryDrag(selectionKey, post.id, orderedIds());
        const out = [];
        for (const id of ids) {
            const p = _postById(id);
            if (!p) continue;
            const item = _dragPost(p);
            if (library) {
                if (!p.remoteId) { item.itemId = p.id; delete item.mediaRef; }
            } else {
                const fav = Favorites.itemId(p);
                if (fav) item.itemId = fav;
            }
            out.push(item);
        }
        return out;
    }

    /// `Api.shareFiles` items for the posts a drag from `post` carries (as `dragPayload`): each
    /// post's original and its name without the extension (the file on disk has the real one).
    function shareItems(post) {
        const out = [];
        for (const id of Selection.carryDrag(selectionKey, post.id, orderedIds())) {
            const p = _postById(id);
            if (p)
                out.push({ path: _downloadPath(p).replace("?download=1", ""),
                           name: ViewerLogic.shareName(p) });
        }
        return out;
    }

    function _tileClicked(post, mods) {
        if (touchScroller.stoppedFling) // the tap stopped a fling
            return;
        const result = Selection.galleryClick(selectionKey, post.id, orderedIds(), mods);
        if (result === "open") {
            openPost(rowsModel.indexOfId(post.id));
            return;
        }
        // Selection clicks (Shift / Cmd) never count as progress.
    }

    // Phone layout: a long-press starts a selection, or selects a range while one is active.
    // Taps go through _tileClicked (a plain click is the same as a touch tap).
    function _tileLongPressed(post) {
        Selection.galleryTouch(selectionKey, post.id, orderedIds(), true);
    }

    // ---- actions ----

    function toggleFavorite(post) {
        // Every post here is a favorite, known by its own id.
        if (favoritesScope) {
            Favorites.removeItems([post.id], function (failed) {
                if (failed > 0)
                    root.notify(qsTr("Favorites could not be updated."));
                else
                    root.postsRemoved([post.id]);
            });
            return;
        }
        Favorites.toggle(post, function (result) {
            if (result === "failed")
                root.notify(qsTr("Favorites could not be updated."));
        });
    }

    function openAlbumPicker(post, anchor) {
        picker.toggleFor(anchor, [_dragPost(post)], { viewId: quickViewId });
    }

    function tileAlbum(post, anchor) {
        const target = QuickAlbum.target(quickViewId);
        if (!target.id) {
            openAlbumPicker(post, anchor);
            return;
        }
        QuickAlbum.toggle(quickViewId, _dragPost(post), function (result) {
            if (result === "gone" || result === "failed") {
                if (result === "failed")
                    root.notify(qsTr("Album could not be updated"));
                root.openAlbumPicker(post, anchor);
                return;
            }
            if (result === "add")
                root.albumAdded(post);
            Library.refreshAlbums();
        });
    }

    function bulkAlbum(anchor) {
        if (picker.opened || picker.visible) {
            picker.closeExplicit();
            return;
        }
        if (Selection.selectionQuery(selectionKey)) {
            picker.openFor(anchor, [], { whole: true, selectionKey: selectionKey, viewId: quickViewId });
            return;
        }
        picker.openFor(anchor, selectedPosts().map(p => _dragPost(p)),
                       { viewId: quickViewId });
    }

    function bulkFavorite() {
        const body = Selection.importRequest(selectionKey, { operation: favoritesAllSelected() ? "remove" : "add",
                                                             destination: "favorite" });
        if (body) {
            bulkImport.start(body);
            return;
        }
        const done = function (failed) {
            if (failed > 0)
                root.notify(qsTr("Favorites could not be updated."));
            else if (root.favoritesScope)
                root.postsRemoved([]);
        };
        if (favoritesScope)
            Favorites.removeItems(selectedPosts().map(p => p.id), done);
        else
            Favorites.bulk(selectedPosts(), done);
    }

    function favoritesAllSelected() {
        const posts = selectedPosts();
        return posts.length > 0 && posts.every(p => Favorites.isFavorite(p));
    }

    function _downloadPath(post) {
        return library && !post.remoteId
            ? "/api/library/originals/" + Api.encode(post.id) + "?download=1"
            : "/api/media/" + post.mediaRef + "?download=1";
    }

    function downloadPost(post) {
        Api.download(_downloadPath(post), ViewerSupport.actId(post), function (r) {
            if (!r.ok)
                root.notify(qsTr("The download could not be started."));
        });
    }

    /// The selected posts as the export names them (item ids, or keys of the acted copies).
    function exportIds() {
        return Selection.selectedIds(selectionKey, orderedIds()).map(function (id) {
            const post = _postById(id);
            return post ? ViewerSupport.actId(post) : id;
        });
    }

    function bulkDownload() {
        // The whole query of a Gelbooru view goes to a folder (the download sheet), not a ZIP.
        const whole = Selection.selectionQuery(selectionKey);
        if (whole && source === "gelbooru") {
            const body = Selection.exportRequest(selectionKey, []);
            if (body)
                downloadSheetRequested(body, whole.query || "", (posts || []).slice(0, 3));
            return;
        }
        const ids = Selection.selectedIds(selectionKey, orderedIds());
        if (!Selection.selectionQuery(selectionKey) && ids.length === 1) {
            const post = _postById(ids[0]);
            if (post)
                downloadPost(post);
            return;
        }
        const body = Selection.exportRequest(selectionKey, exportIds());
        if (!body)
            return;
        Api.exportItems(body, "panbooru.zip", function (r) {
            if (!r.ok)
                root.notify(r.code === "PAYLOAD_TOO_LARGE" ? qsTr("That selection is too large to download.")
                                             : qsTr("The download could not be prepared."));
        });
    }

    /// A slideshow from the first selected post, or from the first one: never a blurred one.
    /// False when there is nothing to start from.
    function startSlideshow() {
        if (!enabled)
            return false;
        const fits = p => p && !(p.blacklisted && revealed[p.id] !== true)
            && (p.availability === undefined || p.availability === "ready");
        const post = selectedPosts().find(fits) || posts.find(fits);
        if (!post)
            return false;
        slideshowRequested(posts.findIndex(p => p && p.id === post.id));
        return true;
    }

    function _menuItems(post) {
        const fav = Favorites.isFavorite(post) || favoritesScope;
        const items = [
            { id: "album", label: qsTr("Add to album"), icon: "book-image" },
            { id: "favorite", label: fav ? qsTr("Unfavorite") : qsTr("Favorite"), icon: "heart" }
        ];
        if (source === "gelbooru" && progressTracking)
            items.push({ id: "progress", label: qsTr("Mark reviewed up to here"), icon: "check" });
        items.push({ id: "slideshow", label: qsTr("Slideshow from here"), icon: "play" });
        items.push({ id: "download", label: qsTr("Download"), icon: "download" });
        if (hasSource(post)) {
            items.push({ id: "source", label: qsTr("Open booru page"), icon: "external",
                         shortcut: Shortcuts.label("open-source") });
            items.push({ id: "copy-link", label: qsTr("Copy booru link"), icon: "link",
                         shortcut: Shortcuts.label("copy-link") });
        }
        if (ImageLookup.offers(post))
            items.push({ id: "find", label: qsTr("Find on Gelbooru"), icon: "search" });
        if (Prefs.developerMode && post.md5)
            items.push({ id: "copy-md5", label: qsTr("Copy MD5"), icon: "hash" });
        if (removable)
            items.push({ id: "remove", label: source === "favorites" ? qsTr("Remove from Favorites")
                                                                      : qsTr("Remove from album"),
                         icon: "trash", danger: true, separator: true });
        return items;
    }

    /// Phone layout: the selection bar's ⋮. The single-post entries of the tile menu when one post
    /// is selected (the bar has the rest), then Select all (as the desktop bar's box: not for a
    /// Multi-Booru search) and Deselect all.
    function selectionMenu(anchor) {
        const posts = selectedPosts();
        const one = !Selection.selectionQuery(selectionKey) && posts.length === 1 ? posts[0] : null;
        const items = one ? _menuItems(one).filter(it => ["progress", "slideshow", "source", "copy-link", "find", "copy-md5"].includes(it.id)) : [];
        const separator = items.length > 0;
        if (!scope.multi)
            items.push({ id: "select-all", label: qsTr("Select all"), icon: "check", separator: separator });
        items.push({ id: "deselect", label: qsTr("Deselect all"), icon: "x",
                     separator: separator && !!scope.multi });
        _menuPost = one;
        _menuAnchor = anchor;
        _menuPoint = Qt.point(anchor.width / 2, anchor.height);
        menu.show(anchor, anchor.width / 2, anchor.height, items);
    }

    function hasSource(post) {
        return !!post && (!!post.remoteId || source === "gelbooru");
    }
    // `edit`: see Viewer.openExternal.
    function openSource(post, edit) {
        if (hasSource(post))
            Qt.openUrlExternally(ViewerLogic.externalUrl(post) + (edit ? "#panbooru-edit" : ""));
    }

    function copyLink(post) {
        if (hasSource(post) && ViewerLogic.copyLink(post))
            root.notify(qsTr("Link copied"));
    }

    function copyMd5(post) {
        if (ViewerLogic.copyMd5(post))
            root.notify(qsTr("MD5 copied"));
    }

    property var _menuPost: null
    property Item _menuAnchor: null
    property point _menuPoint: Qt.point(0, 0)   // in _menuAnchor's coordinates

    ContextMenu {
        id: menu
        onTriggered: id => {
            if (id === "select-all") {
                root.toggleSelectAll();
                return;
            }
            if (id === "deselect") {
                root.deselectAll();
                return;
            }
            if (!root._menuPost)
                return;
            // As it is now: a better copy may have come while the menu was open.
            const post = root._postById(root._menuPost.id) || root._menuPost;
            switch (id) {
            // Where the menu was, not below the tile.
            case "album":
                picker.openFor(root._menuAnchor, [root._dragPost(post)],
                               { viewId: root.quickViewId, at: root._menuPoint });
                break;
            case "favorite": root.toggleFavorite(post); break;
            case "progress": root.progressRequested(post); break;
            case "slideshow": root.slideshowRequested(root.posts.findIndex(p => p && p.id === post.id)); break;
            case "download": root.downloadPost(post); break;
            case "source": root.openSource(post, false); break;
            case "copy-link": root.copyLink(post); break;
            case "find": ImageLookup.findPost(post); break;
            case "copy-md5": root.copyMd5(post); break;
            case "remove": root.removeRequested([post.id]); break;
            }
        }
        onClosed: Layers.remove(menu)
        onOpened: Layers.push(menu, function () { menu.closeExplicit(); })
    }

    AlbumPicker {
        id: albumPicker
        onChanged: {
            Library.refreshAlbums();
        }
    }

    // ---- view ----

    Flickable {
        id: list
        WheelScroller { flickable: list }
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: footer.y + footer.height
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        // Touch drags go through the TouchScroller below; phones fling further, like Android.
        interactive: !touchScroller.enabled
        flickDeceleration: Shell.compact ? 2500 : 4000
        maximumFlickVelocity: Shell.compact ? 8000 : 6000
        visible: rowsModel.postCount > 0
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }

        Loader {
            id: headerLoader
            y: root.headerHeight
            width: list.width
            sourceComponent: root.header
        }

        Item {
            id: footer
            y: tiles.y + tiles.height
            width: list.width
            height: 72
            Spinner {
                anchors.centerIn: parent
                size: 22
                running: root.loading && rowsModel.postCount > 0
            }
            Row {
                anchors.centerIn: parent
                spacing: 10
                visible: root.errorText !== "" && rowsModel.postCount > 0
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.errorText
                    width: Math.min(implicitWidth, list.width - 140)
                    wrapMode: Text.WordWrap
                    color: Theme.textMuted
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                PbButton {
                    text: qsTr("Retry")
                    implicitHeight: 30
                    onClicked: root.retry()
                }
            }
        }

        onContentYChanged: {
            // A relayout keeps what is in view in place; that is no scrolling.
            const dy = root._relayouting ? 0 : list.contentY - root._lastContentY;
            if (list.contentY !== root._lastContentY)
                root._pointerMoved = false;
            root._lastContentY = list.contentY;
            if (!root._relayouting)
                root._resizeAnchor = null;
            root.scrolled(list.contentY, dy);
            root._checkPreload();
        }
        onContentHeightChanged: root._checkPreload()
        onHeightChanged: root._checkPreload()

        GalleryTiles {
            id: tiles
            y: root.headerHeight + (headerLoader.item ? headerLoader.height : 0)
            width: list.width
            height: rowsModel.count > 0 ? rowsModel.totalHeight + rowsModel.rowGap : 0
            rows: rowsModel
            viewTop: list.contentY - y
            viewHeight: list.height
            sidePadding: root.sidePadding
            onLayoutRequested: root._relayout()
            delegate: GalleryTile {
                id: tile
                // Set by GalleryTiles: -1 while the tile is spare.
                property int postIndex: -1
                // A spare tile that gets another post drops what it kept for the old one.
                readonly property string _postId: post.id || ""
                on_PostIdChanged: resetForReuse()
                readonly property bool isFavorite: Favorites.isFavorite(post)
                /// The whole post, for anything that acts on it; `post` is the thin tile post.
                function fullPost() { return rowsModel.postAt(postIndex); }
                library: root.library && !post.mediaRef
                dragEnabled: root.dragEnabled && !Shell.compact
                blurred: root._blacklistedIds[post.id] === true
                         && root.revealed[post.id] !== true
                selecting: root.selecting
                selected: Selection.revision >= 0 && Selection.isSelected(root.selectionKey, post.id)
                favorite: !root.favoritesScope && isFavorite
                heartFilled: root.favoritesScope || isFavorite
                boorus: root.showBoorus ? root._boorusOf(post) : []
                lastViewed: root.lastViewedId !== "" && root.lastViewedId === post.id
                frontier: postIndex >= 0 && postIndex === root.frontierIndex
                inTarget: root._quickTargetId !== ""
                          && QuickAlbum.inAlbum(root._quickTargetId, ViewerSupport.actId(post))
                targetName: root._quickTarget.name || ""

                Drag.dragType: Drag.Automatic
                Drag.supportedActions: Qt.CopyAction
                Drag.proposedAction: Qt.CopyAction
                Drag.onDragFinished: dropAction => {
                    Drag.active = false;
                    // Dropped outside the app (or nowhere) while an original was still not
                    // on disk: shareFiles has started fetching it.
                    if (dropAction === Qt.IgnoreAction && tile._missingFiles > 0)
                        root.notify(qsTr("Getting the original. Drag again in a moment to drop it as a file."));
                }
                property int _missingFiles: 0

                onHoveredChanged: root._tileHovered(tile, hovered)
                onActiveFocusChanged: root._tileFocused(tile, activeFocus)
                onClicked: mods => root._tileClicked(post, mods)
                onLongPressed: root._tileLongPressed(post)
                onBetterThumbWanted: rowsModel.useBetterThumb(post.id)
                onRevealClicked: root.revealRequested(post.id)
                onHeartClicked: root.toggleFavorite(fullPost())
                onAlbumClicked: anchor => root.tileAlbum(fullPost(), anchor)
                onMenuRequested: (mx, my) => {
                    const full = fullPost();
                    root._menuPost = full;
                    root._menuAnchor = tile;
                    root._menuPoint = Qt.point(mx, my);
                    menu.show(tile, mx, my, root._menuItems(full));
                }
                // The posts for albums in this app, plus their original files for other apps
                // (a chat, the file manager). Starts once both the drag image and the files
                // are ready; the files never wait for the network.
                onDragStarted: {
                    const post = fullPost();
                    const json = JSON.stringify(root.dragPayload(post));
                    let image = "", files = null;
                    // The drag image is the tile scaled down; it stays under the cursor where
                    // the press grabbed it.
                    const imageWidth = Math.min(width, 220);
                    const scale = width > 0 ? imageWidth / width : 1;
                    const grab = tile.dragPressPosition;
                    const start = function () {
                        if (image === "" || files === null)
                            return;
                        const data = { "application/x-panbooru-posts": json };
                        if (files.urls.length > 0)
                            data["text/uri-list"] = files.urls;
                        tile._missingFiles = files.missing;
                        tile.Drag.mimeData = data;
                        tile.Drag.imageSource = image;
                        tile.Drag.hotSpot = Qt.point(grab.x * scale, grab.y * scale);
                        tile.Drag.active = true;
                    };
                    Api.shareFiles(root.shareItems(post), function (r) { files = r; start(); });
                    tile.grabToImage(function (result) { image = result.url; start(); },
                                     Qt.size(imageWidth, imageWidth * height / width));
                }
            }
        }
    }

    TouchScroller {
        id: touchScroller
        flickable: list
        anchors.fill: list
        enabled: Shell.compact
    }

    // The view's armed album, looked up once for every tile.
    readonly property var _quickTarget: source === "gelbooru" && quickViewId !== ""
                                        ? QuickAlbum.target(quickViewId) : ({})
    readonly property string _quickTargetId: _quickTarget.id || ""


    // Placeholders while a new search loads (replaces the previous results).
    Flow {
        visible: root.loading && rowsModel.postCount === 0 && root.errorText === ""
        x: root.sidePadding
        y: root.headerHeight
        width: root.width - 2 * root.sidePadding
        spacing: Theme.thumbnailGap
        Repeater {
            model: 8
            delegate: Rectangle {
                required property int index
                width: 120 + ((index * 37) % 5) * 40
                height: root.rowHeight
                radius: Theme.tileRadius
                color: Theme.tileBg
                opacity: 0.55 + 0.25 * Math.sin(index)
            }
        }
    }

    Column {
        visible: rowsModel.postCount === 0 && !root.loading && (root.errorText !== "" || root.emptyText !== "")
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.headerHeight + 80
        spacing: 12
        Text {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.errorText !== "" ? root.errorText : root.emptyText
            width: Math.min(implicitWidth, root.width - 48)
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            color: root.errorText !== "" ? Theme.text : Theme.textFaint
            font.pixelSize: 15
            font.family: Theme.fontFamily
        }
        Loader {
            anchors.horizontalCenter: parent.horizontalCenter
            active: root.errorText === "" && root.emptyAction !== null
            visible: active
            sourceComponent: root.emptyAction
        }
        PbButton {
            visible: root.errorText !== ""
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Retry")
            onClicked: root.retry()
        }
    }

    // ---- action keys on the hovered tile (docs/features/drag-and-hover-actions.md) ----
    // Favorite, album (Shift+S: always the picker) and download act on the tile under the
    // pointer, else the focused tile, else the selection (Selection.keyTarget). A tile that slid
    // under a still pointer while scrolling is not a target until the pointer moves. AppShell
    // calls actionKey() for the gallery under the pointer, wherever keyboard focus is.

    property Item _hoverTile: null
    property Item _focusTile: null
    property bool _pointerMoved: false
    property point _pointerAt: Qt.point(-1, -1)

    function _tileHovered(tile, hovered) {
        if (hovered)
            _hoverTile = tile;
        else if (_hoverTile === tile)
            _hoverTile = null;
    }
    function _tileFocused(tile, focused) {
        if (focused)
            _focusTile = tile;
        else if (_focusTile === tile)
            _focusTile = null;
    }
    on_HoverTileChanged: {
        if (_hoverTile)
            Shell.keyGallery = root;
        else if (Shell.keyGallery === root)
            Shell.keyGallery = null;
    }
    Component.onDestruction: {
        if (Shell.keyGallery === root)
            Shell.keyGallery = null;
        if (Shell.gallery === root)
            Shell.gallery = null;
    }
    readonly property bool _onScreen: visible
    on_OnScreenChanged: if (_onScreen) Shell.gallery = root

    HoverHandler {
        // Scrolling re-delivers hover at the same scene position; only a real move counts.
        onPointChanged: {
            const p = point.scenePosition;
            if (p.x !== root._pointerAt.x || p.y !== root._pointerAt.y) {
                root._pointerAt = p;
                root._pointerMoved = true;
            }
        }
    }

    /// Handles a favorite / album / download / open-source key for this gallery; false when it is
    /// not one or there is nothing to act on.
    function actionKey(event) {
        // Not under the viewer or a menu; this gallery's own picker may be open (S closes it), and
        // its selection is a layer too (the page's, for Escape).
        const ownLayers = (selecting ? 1 : 0) + (Layers.has(picker) ? 1 : 0);
        if (Shell.compact || !visible || Layers.depth > ownLayers)
            return false;
        const plainShiftS = event.key === Qt.Key_S && (event.modifiers & Qt.ShiftModifier)
            && !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))
            && !Shortcuts.isTextFocused();
        let action;
        if (Shortcuts.matches(event, "favorite")) action = "favorite";
        else if (Shortcuts.matches(event, "album")) action = "album";
        else if (Shortcuts.matches(event, "download")) action = "download";
        else if (Shortcuts.matches(event, "open-source")) action = "source";
        else if (Shortcuts.matches(event, "open-source-edit")) action = "source-edit";
        else if (Shortcuts.matches(event, "copy-link")) action = "copy-link";
        else if (plainShiftS) action = "picker";
        else return false;

        const live = t => t && t.visible && t.postIndex >= 0 ? t : null;
        const hovered = live(_hoverTile);
        const focused = live(_focusTile);
        const target = Selection.keyTarget(selectionKey, hovered ? hovered.post.id : "", _pointerMoved,
                                           focused ? focused.post.id : "");
        if (target.kind === "none")
            return false;
        if (event.isAutoRepeat)
            return true;
        const tile = hovered && hovered.post.id === target.id ? hovered
                   : focused && focused.post.id === target.id ? focused
                   : hovered && _pointerMoved ? hovered : focused;
        // One page, never one per selected post: the tile under the pointer or with focus.
        if (action === "source" || action === "source-edit" || action === "copy-link") {
            if (!tile || !hasSource(tile.post))
                return false;
            if (action === "copy-link")
                copyLink(tile.fullPost());
            else
                openSource(tile.fullPost(), action === "source-edit");
            return true;
        }
        if (target.kind === "selection") {
            if (action === "favorite") bulkFavorite();
            else if (action === "download") bulkDownload();
            else if (tile) bulkAlbum(tile.albumAnchor);
            else return false;
            return true;
        }
        const post = tile.fullPost();
        if (action === "favorite") toggleFavorite(post);
        else if (action === "album") tileAlbum(post, tile.albumAnchor);
        else if (action === "picker") openAlbumPicker(post, tile.albumAnchor);
        else downloadPost(post);
        return true;
    }

    // Takes keyboard focus when the page asks for it so single-key shortcuts reach the page.
    Keys.onPressed: event => {
        if (actionKey(event)) {
            event.accepted = true;
        } else if (Shortcuts.matches(event, "select-all")) {
            root.toggleSelectAll();
            event.accepted = true;
        } else if (Shortcuts.matches(event, "deselect")) {
            if (root.selecting)
                root.deselectAll();
            event.accepted = true;
        }
    }
}
