import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Exploration page (UI Decisions sections 2-6, 16, 27): search row, justified gallery of the
// active view's results, the viewer overlay and the floating progress/target pill.
//
// The search itself (requests, paging, retry, posted-day windows, per-view storage in `Workspace`)
// is `ExploreSearch` (src/app/exploresearch.h); this page wires it to the search row, the gallery
// and the viewer. Tag actions from the viewer arrive as tagActivated(tag, "replace" | "append" |
// "branch").
Item {
    id: page

    property var params: ({})

    readonly property bool ready: Workspace.phase === "ready"
    readonly property string viewId: Workspace.activeId
    readonly property string viewMode: Workspace.activeView.mode || "gallery"
    readonly property string viewPostId: Workspace.activeView.postId || ""
    readonly property bool viewing: viewMode === "viewer"
    /// The viewer is open and opaque. During its open/close morph the gallery shows through, so
    /// the gallery's chrome stays up until then.
    readonly property bool viewerCovers: viewing && viewerLoader.item !== null && viewerLoader.item.coversGallery === true

    /// The view searches every usable booru.
    readonly property bool multi: Workspace.activeView.multi === true
    /// The booru suggestions and tag categories come from: the view's, or the default one of a
    /// Multi-Booru view.
    readonly property string tagBooru: multi ? BoorusController.defaultBooru
                                             : Workspace.activeView.booru || ""

    readonly property var posts: results.posts
    property var progress: ({})
    property bool searchHidden: false
    // Saved search state of the applied query.
    property bool savedMatch: false
    property string savedId: ""
    property string savedLabel: ""
    property string tagCategory: ""
    property var suggestions: []

    property string handledId: ""
    property string handledQuery: ""
    // Restores before the page was opened are none of its own (sync() ends the binding).
    property int handledRestores: Workspace.searchesRestored
    property bool acceptScroll: false
    property real lastTop: 0
    property var pending: null          // filters for the next query change, consumed by sync()
    property int suggestToken: 0
    property int savedToken: 0

    ExploreSearch {
        id: results
        source: SourceController
        workspace: Workspace
        ready: page.ready
        onPostsUpdated: posts => gallery.updatePosts(posts)
    }

    readonly property var viewerComponent: Qt.createComponent("Panbooru", "Viewer")
    readonly property bool viewerAvailable: viewerComponent && viewerComponent.status === Component.Ready
    // Reads that only make a binding follow a change must count for its value: the compiler drops
    // the others, `(posts, ...)` for one.
    readonly property int viewerIndex: viewing && posts.length > 0 ? results.indexOf(viewPostId) : -1
    readonly property var quickTarget: QuickAlbum.target(viewId)
    /// Review progress is tracked (and shown) only while an album is armed for this view.
    readonly property bool tracking: quickTarget.id !== undefined && quickTarget.id !== ""
    readonly property int furthest: tracking && progress && progress.furthest ? progress.furthest : 0
    /// Continue goes to the first post after the frontier (the next one to review).
    readonly property var nextPost: furthest > 0 && posts.length > 0
                                    ? posts[Math.min(furthest, posts.length - 1)] : null
    /// The post last opened in the viewer (either direction, whether or not tracking).
    readonly property string lastViewedId: Workspace.activeView.lastViewedId || ""
    /// Re-evaluated on scroll: the dock offers a jump back only when the tile is off-screen.
    readonly property bool lastViewedOffscreen: (gallery.scrollTop, gallery.height, gallery.rowCount, posts,
                                                 lastViewedId !== "" && results.contains(lastViewedId)
                                                 && !gallery.postVisible(lastViewedId))
    readonly property bool showJumpBack: !tracking && lastViewedOffscreen
    readonly property bool showDock: tracking || showJumpBack

    function syncTracking() {
        if (viewId !== "")
            Workspace.setProgressTracking(viewId, tracking);
    }
    onTrackingChanged: syncTracking()
    onViewIdChanged: { syncTracking(); revealed = ({}); }

    focus: true

    // A safe workspace intersects the view's own rating filter with General (never rewrites it);
    // a filter without General therefore has nothing to show.
    readonly property bool safeFilterEmpty: results.safeFilterEmpty(Workspace.activeView, Workspace.safeMode)

    // ---- tag blacklist (docs/features/tag-blacklist.md, "Explore: left out upstream") ----

    /// {state, leftOut, skipped, hidden} of the active view's search: the list it was applied
    /// with, and how many posts it hid (-1 while unknown).
    readonly property var blacklistIndicator:
        results.blacklistRevision >= 0 && results.settledKey.length >= 0
        ? results.blacklistIndicator(Workspace.activeView) : ({})
    /// Tag categories of the listed terms on `tagBooru`, for the tooltip colors, keyed
    /// "<booru>\n<term>" ("" while unknown).
    property var blacklistCategories: ({})
    onBlacklistIndicatorChanged: lookupBlacklistCategories()

    function blacklistKey(term) {
        return tagBooru + "\n" + term;
    }

    function lookupBlacklistCategories() {
        const booru = tagBooru;
        const terms = (blacklistIndicator.leftOut || []).concat(blacklistIndicator.skipped || []);
        const names = terms.filter(t => t.indexOf("rating:") !== 0
                                   && blacklistCategories[booru + "\n" + t] === undefined);
        if (names.length === 0)
            return;
        SourceController.tagCategories(names, function (r) {
            if (!page || !r.ok) // no page: it went away before the answer came
                return;
            const next = Object.assign({}, page.blacklistCategories);
            // A name without an answer is asked for again with the next search.
            for (const name of names.filter(n => r.unanswered.indexOf(n) < 0))
                next[booru + "\n" + name] = r.categories[name] || "";
            page.blacklistCategories = next;
        }, booru);
    }

    function styledTerm(term) {
        const escaped = term.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        const color = term.indexOf("rating:") === 0 ? Theme.textMuted
                    : (search.categoryColors[blacklistCategories[blacklistKey(term)]] || Theme.blue);
        return "<font color='" + color + "'>" + escaped + "</font>";
    }

    readonly property string blacklistTooltip: {
        const b = blacklistIndicator;
        const lines = [];
        const hint = text => "<font color='" + Theme.textFaint + "'><small>" + text + "</small></font>";
        if (b.state === "off") {
            lines.push(qsTr("Searched without the blacklist"));
            lines.push(hint(qsTr("Click to search with the blacklist")));
        } else if (b.state === "on") {
            if (b.hidden > 0)
                lines.push(b.hidden === 1 ? qsTr("1 post left out of this search")
                           : qsTr("%1 posts left out of this search").arg(Number(b.hidden).toLocaleString(Qt.locale("en_US"), "f", 0)));
            if (b.leftOut.length > 0)
                lines.push(qsTr("Left out: %1").arg(b.leftOut.map(styledTerm).join(", ")));
            if (b.skipped.length > 0)
                lines.push("<font color='" + Theme.textMuted + "'>"
                           + qsTr("Not left out (in the query): %1").arg(b.skipped.map(styledTerm).join(", "))
                           + "</font>");
            lines.push(hint(qsTr("Click to search without the blacklist")));
        }
        return lines.join("<br>");
    }

    /// The Blacklist filter: runs the applied search again in this view without the blacklist, or
    /// with the current list again. What is staged in the search row stays staged.
    function toggleBlacklist() {
        const v = Workspace.activeView;
        if (!v.id || blacklistIndicator.state === "")
            return;
        Selection.exit(v.id);
        suggestions = [];
        results.toggleBlacklist(v.id);
        gallery.scrollToTop();
        searchHidden = false;
    }

    // Saved, renamed or deleted elsewhere: in the sidebar, on the Saved searches page.
    Connections {
        target: SavedSearchesController
        function onSavedSearchesChanged() {
            if (page.ready && page.handledId !== "")
                page.matchSaved();
        }
    }

    Connections {
        target: SourceController
        function onSuggestionsReady(token, list) {
            if (token === page.suggestToken)
                page.suggestions = list;
        }
        function onTagMatchSaved(token, ok) { page.tagMatchSaved(token, ok); }
        function onSavedMatchFinished(token, ok, matched, id, label) {
            if (token !== page.savedToken) return;
            page.savedMatch = matched;
            page.savedId = id;
            page.savedLabel = label;
        }
        function onSaveSearchFinished(ok, code, conflict, id, label) {
            if (conflict) {
                page.savedMatch = true;
                page.savedId = id;
                return;
            }
            if (!ok) {
                Toasts.show(qsTr("The search could not be saved."), { tone: "info" });
                return;
            }
            page.savedMatch = true;
            page.savedId = id;
            page.savedLabel = label;
            Library.refreshSavedSearches();
            SavedSearchesController.keepCover(id);
        }
        function onDeleteSavedFinished(id, ok) {
            if (!ok) return;
            page.savedMatch = false;
            page.savedId = "";
            page.savedLabel = "";
            Library.refreshSavedSearches();
        }
    }

    // ---- searching ----

    /// Without filters: the search back or forward brought back, as it was applied.
    function restartSearch(id, query, f) {
        Selection.exit(id);
        suggestions = [];
        if (f)
            results.restart(id, query, f);
        else
            results.restore(id);
        gallery.scrollToTop();
        searchHidden = false;
        syncRow();
        refreshSaved();
    }

    /// Moves the active view to another booru and searches the typed text there at once. The
    /// view's own booru picked again while it was unavailable searches it again.
    function pickBooru(id) {
        const v = Workspace.activeView;
        if (!v.id || id === "")
            return;
        if (id === v.booru) {
            results.retryUnavailable();
            return;
        }
        Workspace.setViewBooru(v.id, id);
        search.submit();
    }

    /// Multi-Booru on or off for the active view; the typed text is searched at once.
    function setMulti(on) {
        const v = Workspace.activeView;
        if (!v.id)
            return;
        Selection.exit(v.id);
        Workspace.setViewMulti(v.id, on);
        search.submit();
    }

    /// Leaves a booru out of the active view's Multi-Booru search, or takes it back in.
    function setLeftOut(id, leftOut) {
        const v = Workspace.activeView;
        if (!v.id)
            return;
        const rest = (v.leftOut || []).filter(b => b !== id);
        Selection.exit(v.id);
        Workspace.setViewLeftOut(v.id, leftOut ? rest.concat([id]) : rest);
        search.submit();
    }

    /// The tag corrections being stored: {token: the view each was made in}.
    property var matchSaves: ({})

    function setTagMatch(booru, name, match) {
        const token = SourceController.setTagMatch(booru, name, match);
        matchSaves[token] = viewId;
        search.tagMatchSaving(token);
    }

    /// Stored: its view is searched again with it, unless another view is shown by now.
    function tagMatchSaved(token, ok) {
        const savedIn = matchSaves[token];
        delete matchSaves[token];
        search.tagMatchSaved(token, ok);
        if (ok && multi && savedIn === viewId)
            search.submit();
    }

    function runSearch(draft, filters) {
        const id = viewId;
        pending = results.submittedFilters(filters, Workspace.activeView);
        Workspace.replaceTag(draft);
        if (pending) {
            const p = pending;
            pending = null;
            restartSearch(id, draft, p);
        }
    }

    function tagAction(tag, mode, anchor) {
        suggestions = [];
        if (mode === "branch") {
            const id = Workspace.branchTag(tag);
            if (id)
                Toasts.show(qsTr("Opened in background"), { id: "opened-in-background",
                    anchorItem: anchor || null,
                    action: { label: qsTr("Open"), run: function () { Workspace.chooseView(id); } } });
            return;
        }
        const keep = mode === "append";
        pending = results.tagActionFilters(Workspace.activeView, keep);
        if (keep) Workspace.appendTag(tag);
        else Workspace.replaceTag(tag);
        if (pending) {
            const p = pending;
            pending = null;
            restartSearch(viewId, Workspace.activeView.query, p);
        }
        Qt.callLater(function () { search.focusEnd(); });
    }

    // ---- view lifecycle ----

    function sync() {
        if (!ready)
            return;
        const v = Workspace.activeView;
        if (!v.id)
            return;
        progress = Workspace.progressFor(v.id);
        // Back and forward can change the filters alone.
        const restored = Workspace.searchesRestored !== handledRestores;
        if (v.id === handledId && v.query === handledQuery && !restored)
            return;
        const switched = v.id !== handledId;
        if (switched)
            storeScroll(); // of the view left, whose posts the gallery still shows
        handledId = v.id;
        handledQuery = v.query;
        handledRestores = Workspace.searchesRestored;
        if (switched)
            switchTo(v, restored);
        else if (restored)
            restartSearch(v.id, v.query, null);
        else
            queryChanged(v);
    }

    /// `restored`: back or forward went to this view and changed its search, so the posts it holds
    /// are of the search before.
    function switchTo(v, restored) {
        suggestions = [];
        search.dismissTagCard();
        acceptScroll = false;
        searchHidden = false;
        pending = null;
        gallery.startOver();
        if (restored) {
            results.adopt(v.id);
            acceptScroll = true;
            restartSearch(v.id, v.query, null);
            return;
        }
        const stored = results.adopt(v.id);
        syncRow();
        refreshSaved();
        if (stored) {
            restoreTimer.view = v;
            restoreTimer.restart();
        } else {
            gallery.scrollToTop();
            acceptScroll = true;
            results.load(v.id, v.query, results.filtersOf(v));
        }
    }

    function queryChanged(v) {
        // The query of the active view changed (tag action, rename).
        const f = pending || results.filtersOf(v);
        pending = null;
        restartSearch(v.id, v.query, f);
    }

    Timer {
        id: restoreTimer
        property var view: null
        interval: 20
        onTriggered: {
            const v = view;
            if (!v || v.id !== page.viewId)
                return;
            const a = v.scrollAnchor;
            if (a && a.id && gallery.restoreAnchor(a)) {
                // anchored
            } else {
                gallery.flick.contentY = gallery.flick.originY + (v.scroll || 0);
            }
            page.lastTop = gallery.scrollTop;
            page.acceptScroll = true;
        }
    }

    function syncRow() {
        const v = Workspace.activeView;
        const f = results.filtersOf(v);
        search.reset(v.query, { rating: f.rating, media: f.media, sort: f.sort },
                     { from: f.postedFrom, to: f.postedTo });
    }

    /** New search (Shell.newSearch): the tag input takes focus once the page is ready. */
    function takeSearchFocus() {
        if (!Shell.searchFocusPending || !ready)
            return;
        Shell.searchFocusPending = false;
        Qt.callLater(function () { search.focusInput(); });
    }

    onReadyChanged: takeSearchFocus()

    Connections {
        target: Shell
        function onFocusSearchRequested() { page.takeSearchFocus(); }
    }

    Connections {
        target: Workspace
        function onActiveViewChanged() { page.sync(); page.followViewer(); }
        function onPhaseChanged() { page.handledId = ""; page.handledRestores = Workspace.searchesRestored; page.sync(); }
        function onViewClosing(id) {
            if (id === page.handledId)
                page.storeScroll();
        }
    }

    Component.onCompleted: {
        SourceController.refreshStatus();
        if (Workspace.phase === "booting")
            Workspace.start();
        syncTracking();
        sync();
        syncSelectionLayer();
        forceActiveFocus();
        takeSearchFocus();
        const q = Qt.application.arguments.indexOf("--explore-query");
        if (q >= 0 && q + 1 < Qt.application.arguments.length)
            debugQuery.query = Qt.application.arguments[q + 1];
        const arg = function (name) {
            const i = Qt.application.arguments.indexOf(name);
            return i >= 0 && i + 1 < Qt.application.arguments.length ? Number(Qt.application.arguments[i + 1]) : -1;
        };
        debugScript.fill = arg("--explore-fill");
        debugScript.open = arg("--explore-open");
        debugScript.scroll = arg("--explore-scroll");
        debugScript.running = debugScript.fill >= 0 || debugScript.open >= 0 || debugScript.scroll >= 0;
    }

    // Dev only: `--explore-query tag` runs a search once the workspace is ready.
    Timer {
        id: debugQuery
        property string query: ""
        interval: 400
        repeat: true
        running: query !== ""
        onTriggered: {
            if (!page.ready || page.handledId === "")
                return;
            stop();
            if (Workspace.activeView.query !== query)
                page.runSearch(query, results.defaultFilters());
            query = "";
        }
    }

    // Dev only: `--explore-fill N` loads until N posts, `--explore-scroll N` jumps to row N,
    // `--explore-open N` opens post N in the viewer.
    Timer {
        id: debugScript
        property int fill: -1
        property int open: -1
        property int scroll: -1
        property int step: 0
        interval: 500
        repeat: true
        onTriggered: {
            if (!page.ready || page.posts.length === 0 || results.loading)
                return;
            if (fill >= 0 && page.posts.length < fill) {
                if (!results.paging) results.loadMore();
                return;
            }
            if (scroll >= 0 && step === 0) {
                step = 1;
                gallery.restoreAnchor({ id: page.posts[Math.min(scroll, page.posts.length - 1)].id, offset: 0 });
                return;
            }
            if (open >= 0 && step < 2) {
                step = 2;
                Workspace.showPost(page.posts[Math.min(open, page.posts.length - 1)].id);
            }
            stop();
        }
    }

    // Keep the gallery on the viewer's post so closing lands there.
    property string followedPost: ""
    function followViewer() {
        if (!viewing || viewPostId === "" || viewPostId === followedPost) {
            if (!viewing) followedPost = "";
            return;
        }
        followedPost = viewPostId;
        const index = results.indexOf(viewPostId);
        if (index < 0) return;
        gallery.scrollToIndex(index);
        Qt.callLater(function () {
            const a = gallery.captureAnchor();
            if (a) Workspace.rememberGalleryScroll(gallery.scrollTop, a.id, a.offset);
        });
    }

    // ---- saved search ----

    readonly property string bookmarkLabel: {
        if (savedMatch && savedLabel) return savedLabel;
        if (!results.loneTag(Workspace.activeView.query || "")) return qsTr("Save search");
        if (tagCategory === "artist") return qsTr("Save artist");
        if (tagCategory === "character") return qsTr("Save character");
        return qsTr("Save search");
    }

    function refreshSaved() {
        savedMatch = false;
        savedId = "";
        savedLabel = "";
        tagCategory = "";
        matchSaved();
        const token = results.loneTag(Workspace.activeView.query || "");
        if (token) {
            SourceController.tagCategories([token], function (r) {
                if (!page || !r.ok) return;
                const category = r.categories[token];
                if (category && results.loneTag(Workspace.activeView.query || "") === token)
                    page.tagCategory = category;
            }, tagBooru);
        }
    }

    /// Looks the applied search up among the saved ones again; what is shown stays until then.
    function matchSaved() {
        if (savedToken) SourceController.cancel(savedToken);
        savedToken = SourceController.matchSaved(results.savedPayload(Workspace.activeView));
    }

    function saveType() {
        if (bookmarkLabel === qsTr("Save artist")) return "artist";
        if (bookmarkLabel === qsTr("Save character")) return "character";
        return "search";
    }

    function requestSaveSearch() {
        if (savedMatch) {
            if (savedId) confirmSaved.open();
            return;
        }
        const body = results.savedPayload(Workspace.activeView);
        body.type = saveType();
        body.name = body.query || qsTr("All posts");
        SourceController.saveSearch(body);
    }

    function deleteSaved() {
        if (!savedId) return;
        SourceController.deleteSavedSearch(savedId);
    }

    ConfirmDialog {
        id: confirmSaved
        title: qsTr("Remove this saved search?")
        message: qsTr("The search stays open; only the saved entry is removed.")
        confirmText: qsTr("Remove")
        danger: true
        onAccepted: page.deleteSaved()
    }

    // ---- autocomplete ----

    Timer {
        id: suggestTimer
        property string value: ""
        interval: 140
        onTriggered: page.fetchSuggestions(value)
    }

    // `term`: the tag at the caret without its `-`, `{` or `~` (SearchRow.queryEdited).
    function fetchSuggestions(term) {
        if (term.length < 2) {
            suggestions = [];
            SourceController.cancel(suggestToken);
            return;
        }
        suggestToken = SourceController.suggest(term, tagBooru);
    }

    // ---- progress and tile actions ----

    // Adding a post to the armed album from its tile counts as reviewing it.
    function markPost(post) {
        const index = results.indexOf(post.id);
        if (index >= 0)
            Workspace.markProgress(viewId, index + 1);
    }

    Connections {
        target: Workspace
        function onProgressMoved(id, from, to) {
            if (id !== page.viewId)
                return;
            Toasts.show(qsTr("Marked reviewed up to #%1").arg(to), {
                tone: "info",
                id: "progress-moved",
                action: { label: qsTr("Undo"), run: function () { Workspace.undoProgress(id, from); } }
            });
        }
    }

    function jumpToLastViewed() {
        const index = results.indexOf(lastViewedId);
        if (index >= 0)
            gallery.scrollToIndex(index);
    }

    function continueAtFurthest(button) {
        const post = nextPost;
        if (!post) return;
        if (viewing) {
            Workspace.showPost(post.id);
            return;
        }
        gallery.restoreAnchor({ id: post.id, offset: 0 });
        Workspace.rememberGalleryScroll(gallery.scrollTop, post.id, 0);
        Workspace.showPost(post.id);
    }

    function syncTargetMembers() {
        const t = QuickAlbum.target(viewId);
        if (t.id && posts.length > 0)
            QuickAlbum.sync(t.id, ViewerSupport.actIds(posts));
    }
    onPostsChanged: { syncTargetMembers(); showAwaited(); }
    /// The post an image lookup found opens in the viewer once its view has it.
    function showAwaited() {
        const awaited = Shell.awaitedPost;
        if (!awaited)
            return;
        if (awaited.view !== viewId || Workspace.activeView.query !== awaited.query) {
            Shell.awaitedPost = null; // another view or search meanwhile
        } else if (results.indexOf(awaited.id) >= 0) {
            Shell.awaitedPost = null;
            Workspace.showPost(awaited.id);
        }
    }
    Connections {
        target: QuickAlbum
        function onEpochChanged() { page.syncTargetMembers(); }
    }
    Connections {
        target: Selection
        function onQuickChanged() { page.syncTargetMembers(); }
    }
    Connections {
        target: Library // in a safe workspace the target counts once the albums are known
        function onAlbumsLoaded() { page.syncTargetMembers(); }
    }

    function undoQuick() {
        QuickAlbum.undo(function (ok) {
            Toasts.show(ok ? qsTr("Removed from the target album") : qsTr("Could not undo"), { tone: "info" });
        });
    }

    // Edit-menu items emit Shortcuts.triggered instead of key events.
    Connections {
        target: Shortcuts
        function onTriggered(id) {
            if (page.viewing || !page.ready)
                return;
            if (id === "select-all") gallery.toggleSelectAll();
            else if (id === "deselect" && gallery.selecting) gallery.deselectAll();
            else if (id === "undo" && Selection.quickHasUndo()) page.undoQuick();
        }
    }

    Keys.onPressed: event => {
        if (Shortcuts.matches(event, "undo") && Selection.quickHasUndo()) {
            QuickAlbum.undo(function (ok) {
                Toasts.show(ok ? qsTr("Removed from the target album") : qsTr("Could not undo"), { tone: "info" });
            });
            event.accepted = true;
        }
    }

    // ---- scrolling ----

    Timer {
        id: saveScroll
        interval: 220
        onTriggered: {
            if (page.acceptScroll && !page.viewing && page.ready)
                page.rememberScroll();
        }
    }

    function rememberScroll() {
        const a = gallery.captureAnchor();
        Workspace.rememberViewScroll(handledId, gallery.scrollTop, a ? a.id : "", a ? a.offset : 0);
    }

    /// The view shown is left: a position that still waits for the timer is stored now.
    function storeScroll() {
        if (!saveScroll.running)
            return;
        saveScroll.stop();
        rememberScroll();
    }

    // Direction comes from dy (the raw contentY change), not from top: top is measured from
    // originY, which jumps when rows above the view are laid out while scrolling up.
    function onScrolled(top, dy) {
        if (!acceptScroll || viewing) {
            lastTop = top;
            return;
        }
        const locked = search.fieldFocused || search.menuOpen || gallery.selecting;
        if (locked || top <= 100)
            searchHidden = false;
        else if (dy !== 0)
            searchHidden = dy > 0;
        lastTop = top;
        saveScroll.restart();
    }

    readonly property bool rowLocked: search.fieldFocused || search.menuOpen || gallery.selecting
    onRowLockedChanged: if (rowLocked) searchHidden = false

    // ---- layout ----

    readonly property real rowMargin: Shell.pageMargin
    readonly property real rowTop: 10

    Gallery {
        id: gallery
        anchors.fill: parent
        visible: page.ready
        posts: page.posts
        source: "gelbooru"
        scope: results.scopeOf(Workspace.activeView)
        revealed: page.revealed
        onRevealRequested: id => page.reveal(id)
        selectionKey: page.viewId
        viewId: page.viewId
        showBoorus: page.multi && !BoorusController.gelbooruOnly
        loading: results.loading || results.paging
        exhausted: results.exhausted
        errorText: page.booruProblem ? "" : results.error !== "" ? results.error : results.batchError
        emptyText: page.booruProblem ? "" : results.settledKey !== page.viewId + ":" + Workspace.activeView.query ? ""
                   : page.safeFilterEmpty ? qsTr("This filter has no General ratings, and this is a safe workspace.")
                   : qsTr("No results")
        emptyAction: page.safeFilterEmpty ? showGeneralButton : null
        headerHeight: page.rowTop + search.height + 14
        lastViewedId: page.viewerCovers ? "" : page.lastViewedId
        progressTracking: page.tracking
        frontierIndex: page.furthest > 0 && !page.viewerCovers ? page.furthest - 1 : -1
        onOpenPost: index => Workspace.showPost(page.posts[index].id)
        onSlideshowRequested: index => {
            Workspace.showPost(page.posts[index].id);
            if (viewerLoader.item)
                viewerLoader.item.startSlideshow();
        }
        onLoadMore: results.loadMore()
        onRetry: results.retry()
        onScrolled: (top, dy) => page.onScrolled(top, dy)
        onAlbumAdded: post => page.markPost(post)
        onProgressRequested: post => {
            const index = results.indexOf(post.id);
            if (index >= 0) Workspace.setProgress(page.viewId, index + 1);
        }
        onNotify: message => Toasts.show(message, { tone: "info" })
        onDownloadSheetRequested: (body, name, posts) => downloadSheet.openWith(body, name, posts)
        enabled: !page.viewing
    }

    DownloadSheet { id: downloadSheet }

    Component {
        id: showGeneralButton
        PbButton {
            objectName: "showGeneral"
            text: qsTr("Show General")
            onClicked: search.showGeneral()
        }
    }

    // The view's booru can't search (switched off, removed, unusable here) or can't run this
    // search: the normal empty state says so, with a way to pick another booru. A safe workspace
    // searches Gelbooru only: a view on another booru says that, with a way back to Gelbooru.
    // A Multi-Booru view has no booru to name: without any booru left it says that, with the same
    // way out; otherwise it shows the gallery's error state.
    readonly property bool booruUnusable: !multi && results.errorCode === "BOORU_UNAVAILABLE"
    readonly property bool booruCannot: !multi && results.errorCode === "BOORU_UNSUPPORTED"
    readonly property bool booruProblem: booruUnusable || booruCannot || results.noBooruLeft
    /// The view's booru by name; a booru that no longer exists at all by its stored id.
    readonly property string booruName: {
        const id = Workspace.activeView.booru || "";
        const entry = (BoorusController.boorus, BoorusController.entry(id));
        return entry && entry.name ? entry.name : id;
    }
    readonly property bool booruUnavailable: page.ready && page.booruUnusable
                                             && !results.loading && !page.viewerCovers
    readonly property bool gelbooruOnlyHere: BoorusController.gelbooruOnly
                                             && (Workspace.activeView.booru || "") !== "gelbooru"

    // Separate states, so none changes its button while hidden (a Row resized while its layout is
    // hidden keeps its old size, and then takes no clicks).
    EmptyState {
        objectName: "booruUnavailable"
        visible: page.booruUnavailable && !page.gelbooruOnlyHere
        anchors.horizontalCenter: parent.horizontalCenter
        y: gallery.headerHeight + 80
        width: Math.min(parent.width - 48, 360)
        title: qsTr("%1 isn't available").arg(page.booruName)
        PbButton {
            text: qsTr("Choose a booru")
            onClicked: search.openBooruMenu()
        }
    }
    EmptyState {
        objectName: "noBooruLeft"
        visible: page.ready && results.noBooruLeft && !page.viewerCovers
        anchors.horizontalCenter: parent.horizontalCenter
        y: gallery.headerHeight + 80
        width: Math.min(parent.width - 48, 360)
        title: qsTr("No booru left to search")
        PbButton {
            text: qsTr("Choose a booru")
            onClicked: search.openBooruMenu()
        }
    }
    EmptyState {
        objectName: "booruSafeOnly"
        visible: page.booruUnavailable && page.gelbooruOnlyHere
        anchors.horizontalCenter: parent.horizontalCenter
        y: gallery.headerHeight + 80
        width: Math.min(parent.width - 48, 360)
        title: qsTr("Safe workspaces search Gelbooru only")
        description: qsTr("This search is set to %1.").arg(page.booruName)
        PbButton {
            text: qsTr("Search Gelbooru")
            onClicked: page.pickBooru("gelbooru")
        }
    }
    EmptyState {
        objectName: "booruUnsupported"
        visible: page.ready && page.booruCannot && !results.loading
                 && !page.viewerCovers
        anchors.horizontalCenter: parent.horizontalCenter
        y: gallery.headerHeight + 80
        width: Math.min(parent.width - 48, 360)
        title: qsTr("%1 can't run this search").arg(page.booruName)
    }

    // Resolving posted days can take a few seconds the first time.
    Column {
        visible: results.resolvingDates && results.loading
        anchors.horizontalCenter: parent.horizontalCenter
        y: gallery.headerHeight + 40
        spacing: 10
        Text {
            textFormat: Text.PlainText
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Finding posts from %1").arg(MediaLogic.postedSummary(results.resolvingFrom, results.resolvingTo).text)
            color: Theme.textMuted
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }
        PbProgressBar {
            anchors.horizontalCenter: parent.horizontalCenter
            indeterminate: true
            width: 260
        }
    }

    SearchRow {
        id: search
        objectName: "searchRow"
        x: page.rowMargin + Shell.navInset
        // Hidden: above the window's top edge, past the status bar the shell is inset from.
        y: page.searchHidden && !gallery.selecting
           ? -(height + 24 + (Overlay.overlay ? Overlay.overlay.SafeArea.margins.top : 0))
           : page.rowTop
        width: page.width - 2 * page.rowMargin - Shell.navInset
        visible: page.ready && !page.viewerCovers
        showDates: true
        suggestions: page.suggestions
        saved: page.savedMatch
        bookmarkLabel: page.bookmarkLabel
        selecting: gallery.selecting
        selectedCount: gallery.selectedCount
        allQuery: gallery.selection.allQuery && gallery.selection.excluded === 0
        z: 5
        Behavior on y { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

        viewKey: page.viewId
        booru: Workspace.activeView.booru || ""
        boorus: BoorusController.usable
        defaultBooru: BoorusController.defaultBooru
        onBooruPicked: id => page.pickBooru(id)
        multi: page.multi
        leftOut: Workspace.activeView.leftOut || []
        booruStates: results.booruStates
        tagMatches: results.tagMatches
        onTagMatchEdited: (booru, name, match) => page.setTagMatch(booru, name, match)
        onMultiToggled: on => page.setMulti(on)
        onLeftOutToggled: (id, leftOut) => page.setLeftOut(id, leftOut)
        onBooruRetried: id => results.retryBooru(id)
        categoryLookup: (names, done) => SourceController.tagCategories(names, function (r) {
            done(r && r.ok ? r.categories : null, r ? r.unanswered : []);
        }, page.tagBooru)
        onQueryEdited: (value, term) => { suggestTimer.value = term; suggestTimer.restart(); }
        onSearch: (query, filters) => page.runSearch(query, filters)
        onFocusReleased: page.forceActiveFocus()
        onBookmarkRequested: page.requestSaveSearch()
        onExitSelection: gallery.exitSelection()
        onSelectAllRequested: gallery.toggleSelectAll()
        onDeselectRequested: gallery.deselectAll()
        onAlbumRequested: anchor => gallery.bulkAlbum(anchor)
        onFavoriteRequested: gallery.bulkFavorite()
        onDownloadRequested: gallery.bulkDownload()
        onMoreRequested: anchor => gallery.selectionMenu(anchor)
        onDatesStaged: (from, to) => results.stageDates(from, to)
        resultTotal: results.total
        blacklistState: page.blacklistIndicator.state
        blacklistTooltip: page.blacklistTooltip
        blacklistHidden: page.blacklistIndicator.hidden === undefined ? -1 : page.blacklistIndicator.hidden
        onBlacklistToggleRequested: page.toggleBlacklist()
    }

    // Selection mode is a layer: Escape leaves it after any open popover. A view keeps its
    // selection while another page is shown, so the page can also start in it.
    function syncSelectionLayer() {
        if (gallery.selecting)
            Layers.push(gallery, function () { gallery.exitSelection(); });
        else
            Layers.remove(gallery);
    }
    Connections {
        target: gallery
        function onSelectingChanged() { page.syncSelectionLayer(); }
    }
    Component.onDestruction: {
        storeScroll();
        Layers.remove(gallery);
    }

    // Floating pill: search progress and the armed album.
    Rectangle {
        id: dock
        visible: page.ready && page.showDock && !page.viewerCovers
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 18
        height: 40
        // A lone pill gets the same inset on all sides; text content needs more room at the ends.
        width: dockRow.implicitWidth + (page.tracking ? 24 : height - 26)
        radius: 20
        color: Theme.popupBg
        border.width: 1
        border.color: Theme.popupBorder
        z: 6

        Row {
            id: dockRow
            anchors.centerIn: parent
            spacing: 10
            // Same accent pill as SearchProgress's Continue button.
            Rectangle {
                id: jumpBack
                visible: page.showJumpBack
                anchors.verticalCenter: parent.verticalCenter
                height: 26
                width: jumpBackRow.implicitWidth + 20
                radius: 13
                color: jumpBackArea.containsMouse ? "#428fb5e5" : "#298fb5e5"
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Back to last viewed")
                Accessible.onPressAction: page.jumpToLastViewed()
                Row {
                    id: jumpBackRow
                    anchors.centerIn: parent
                    spacing: 6
                    Icon { name: "eye"; size: 14; color: Theme.blue; anchors.verticalCenter: parent.verticalCenter }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Last viewed")
                        color: Theme.blue
                        font.pixelSize: Theme.fontSize
                        font.weight: Font.DemiBold
                        font.family: Theme.fontFamily
                    }
                }
                MouseArea {
                    id: jumpBackArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: page.jumpToLastViewed()
                }
                Keys.onReturnPressed: page.jumpToLastViewed()
                Keys.onSpacePressed: page.jumpToLastViewed()
                FocusRing { baseRadius: 13; shown: jumpBack.activeFocus }
                PbToolTip { visible: jumpBackArea.containsMouse; text: qsTr("Back to last viewed") }
            }
            SearchProgress {
                visible: page.furthest > 0
                anchors.verticalCenter: parent.verticalCenter
                progress: page.progress
                showContinue: page.nextPost !== null
                onContinueClicked: button => page.continueAtFurthest(button)
            }
            Rectangle {
                visible: page.furthest > 0
                width: 1; height: 18
                anchors.verticalCenter: parent.verticalCenter
                color: Theme.separator
            }
            Row {
                visible: page.quickTarget.id !== undefined && page.quickTarget.id !== ""
                spacing: 6
                anchors.verticalCenter: parent.verticalCenter
                Icon { name: "book-image"; size: 16; color: Theme.green; anchors.verticalCenter: parent.verticalCenter }
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Quick add to %1").arg(page.quickTarget.name || "")
                    color: Theme.text
                    elide: Text.ElideRight
                    width: Math.min(implicitWidth, 220)
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                IconButton {
                    iconName: "x"
                    label: qsTr("Stop quick add")
                    iconSize: 14
                    implicitWidth: 24; implicitHeight: 24
                    anchors.verticalCenter: parent.verticalCenter
                    onClicked: Selection.clearQuickTarget(page.viewId)
                }
            }
        }
    }

    /// A post opened by its id is drawn blurred when the blacklist matches it; Show on its tile
    /// shows it until another view is.
    property var revealed: ({})
    function reveal(id) {
        const next = Object.assign({}, revealed);
        next[id] = true;
        revealed = next;
    }

    // ---- viewer ----

    Loader {
        id: viewerLoader
        // Covers the whole window (sidebar included), like the web client's fixed viewer.
        parent: Shell.viewerHost ? Shell.viewerHost : page
        anchors.fill: parent
        active: page.viewing && page.ready && page.viewerAvailable
        sourceComponent: page.viewerComponent
        z: 20
        onLoaded: {
            item.posts = Qt.binding(() => page.posts);
            item.index = Qt.binding(() => page.viewerIndex);
            item.revealed = Qt.binding(() => page.revealed);
            item.source = "gelbooru";
            item.albumId = "";
            item.viewKey = Qt.binding(() => page.viewId);
            item.gallery = gallery;
            item.moreComing = Qt.binding(() => results.moreComing);
            item.keyForward = [page];
        }
    }

    Connections {
        target: viewerLoader.item
        ignoreUnknownSignals: true
        function onCloseRequested() { Workspace.hideViewer(); }
        function onIndexMoved(index) {
            if (index >= 0 && index < page.posts.length)
                Workspace.showPost(page.posts[index].id);
        }
        function onLoadMoreRequested() { results.loadMore(); }
        function onKeepLoadingRequested() { results.keepLoading(); }
        function onTagActivated(tag, mode, anchor) { page.tagAction(tag, mode, anchor); }
    }

    // Fallback while the viewer is not available.
    Rectangle {
        visible: page.viewing && page.ready && !page.viewerAvailable
        anchors.fill: parent
        color: Theme.background
        z: 20
        Column {
            anchors.centerIn: parent
            spacing: 14
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("The viewer is not available in this build.")
                color: Theme.textMuted
                font.pixelSize: 15
                font.family: Theme.fontFamily
            }
            PbButton {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Back to results")
                onClicked: Workspace.hideViewer()
            }
        }
    }

    Item {
        visible: !page.ready
        anchors.fill: parent
        Spinner { anchors.centerIn: parent; size: 28 }
    }
}
