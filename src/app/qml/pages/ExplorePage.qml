import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Exploration page (UI Decisions sections 2-6, 16, 27): search row, justified gallery of the
// active view's results, the viewer overlay and the floating progress/target pill.
//
// Searches run through POST /api/source/gelbooru/search (body {query, page, ratings?}); results,
// paging and progress are stored per view in the `Workspace` singleton so switching views,
// returning from the viewer and restarting restore them. Tag actions from the viewer arrive as
// tagActivated(tag, "replace" | "append" | "branch").
Item {
    id: page

    property var params: ({})

    readonly property int pageSize: 20
    readonly property var ratingChoices: ["General", "Sensitive", "Questionable", "Explicit"]
    readonly property var mediaChoices: ["Images", "Animated images", "Videos"]
    readonly property bool ready: Workspace.phase === "ready"
    readonly property string viewId: Workspace.activeId
    readonly property string viewMode: Workspace.activeView.mode || "gallery"
    readonly property string viewPostId: Workspace.activeView.postId || ""
    readonly property bool viewing: viewMode === "viewer"
    /// The viewer is open and opaque. During its open/close morph the gallery shows through, so
    /// the gallery's chrome stays up until then.
    readonly property bool viewerCovers: viewing && viewerLoader.item !== null && viewerLoader.item.coversGallery === true

    property var posts: []
    property bool loading: false
    property bool paging: false
    property string error: ""
    property string batchError: ""
    property bool exhausted: false
    property var progress: ({})
    property bool searchHidden: false
    property bool floating: false
    property bool resolvingDates: false
    property string resolvingLabel: ""
    // Saved search state of the applied query.
    property bool savedMatch: false
    property string savedId: ""
    property string savedLabel: ""
    property string tagCategory: ""
    property var suggestions: []

    property string handledId: ""
    property string handledQuery: ""
    property int requestId: 0
    property bool acceptScroll: false
    property real lastTop: 0
    property var pending: null          // filters for the next query change, consumed by sync()
    property double lastPageAt: 0
    property var idSet: ({})
    property var windowCache: ({})
    property int suggestToken: 0
    property int savedToken: 0
    property var searchCallbacks: ({})   // SourceController.search token -> callback
    property var boundsCallbacks: ({})   // SourceController.dateBounds token -> callback
    property string settledKey: ""

    readonly property var viewerComponent: Qt.createComponent("Panbooru", "Viewer")
    readonly property bool viewerAvailable: viewerComponent && viewerComponent.status === Component.Ready
    readonly property int viewerIndex: {
        if (!viewing)
            return -1;
        for (let i = 0; i < posts.length; ++i) {
            if (posts[i].id === viewPostId)
                return i;
        }
        return -1;
    }
    readonly property var quickTarget: (Selection.quickRevision, Selection.quickTarget(viewId))
    /// Review progress is tracked (and shown) only while an album is armed for this view.
    readonly property bool tracking: quickTarget.id !== undefined && quickTarget.id !== ""
    readonly property int furthest: tracking && progress && progress.furthest ? progress.furthest : 0
    /// Continue goes to the first post after the frontier (the next one to review).
    readonly property var nextPost: furthest > 0 && posts.length > 0
                                    ? posts[Math.min(furthest, posts.length - 1)] : null
    /// The post last opened in the viewer (either direction, whether or not tracking).
    readonly property string lastViewedId: Workspace.activeView.lastViewedId || ""
    /// Re-evaluated on scroll: the dock offers a jump back only when the tile is off-screen.
    readonly property bool lastViewedOffscreen: (gallery.scrollTop, gallery.height, gallery.rowCount,
                                                 lastViewedId !== "" && idSet[lastViewedId] === true
                                                 && !gallery.postVisible(lastViewedId))
    readonly property bool showJumpBack: !tracking && lastViewedOffscreen
    readonly property bool showDock: tracking || showJumpBack

    function syncTracking() {
        if (viewId !== "")
            Workspace.setProgressTracking(viewId, tracking);
    }
    onTrackingChanged: syncTracking()
    onViewIdChanged: syncTracking()

    focus: true

    // ---- filters ----

    function defaultFilters() {
        return { rating: ratingChoices.slice(), media: mediaChoices.slice(), sort: "Newest", seed: 0,
                 postedFrom: "", postedTo: "" };
    }

    function filtersOf(view) {
        const a = view.applied;
        if (a && a.query === view.query) {
            const f = { rating: (a.rating || []).slice(), media: (a.media || []).slice(), sort: a.sort || "Newest",
                        seed: a.seed || 0, postedFrom: a.postedFrom || "", postedTo: a.postedTo || "" };
            if (a.fromId !== undefined) f.fromId = a.fromId;
            if (a.toId !== undefined) f.toId = a.toId;
            return f;
        }
        return defaultFilters();
    }

    function currentFilters() {
        return filtersOf(Workspace.activeView);
    }

    // A safe workspace intersects the view's own rating filter with General (never rewrites it);
    // a filter without General therefore has nothing to show.
    readonly property bool safeFilterEmpty: {
        if (!Workspace.safeMode)
            return false;
        const rating = filtersOf(Workspace.activeView).rating;
        return rating.length > 0 && rating.length < ratingChoices.length && rating.indexOf("General") < 0;
    }

    function appliedMap(query, f) {
        const m = { query: query, rating: f.rating.slice(), media: f.media.slice(), sort: f.sort };
        if (f.sort === "Random") m.seed = f.seed;
        if (f.postedFrom) m.postedFrom = f.postedFrom;
        if (f.postedTo) m.postedTo = f.postedTo;
        if (f.fromId !== undefined) m.fromId = f.fromId;
        if (f.toId !== undefined) m.toId = f.toId;
        return m;
    }

    function sortTag(sort, seed) {
        if (sort === "Oldest") return "sort:id:asc";
        if (sort === "Highest score") return "sort:score";
        if (sort === "Random") return "sort:random:" + seed;
        return "";
    }

    function mediaTag(selected) {
        const images = selected.indexOf("Images") >= 0;
        const animated = selected.indexOf("Animated images") >= 0;
        const videos = selected.indexOf("Videos") >= 0;
        if ((images && animated && videos) || (!images && !animated && !videos)) return "";
        if (videos && !images && !animated) return "video";
        if (animated && !images && !videos) return "animated";
        if (!images) return "";
        return [videos ? "" : "-video", animated ? "" : "-animated"].filter(Boolean).join(" ");
    }

    function upstreamQuery(query, f) {
        const extra = MediaLogic.postedWindowTags(f.fromId === undefined ? null : f.fromId,
                                                  f.toId === undefined ? null : f.toId)
            .concat([sortTag(f.sort, f.seed), mediaTag(f.media)]).filter(Boolean);
        return extra.length ? (query + " " + extra.join(" ")).trim() : query;
    }

    function loneTag(query) {
        const tokens = query.trim().split(/\s+/).filter(Boolean);
        if (tokens.length !== 1 || tokens[0].charAt(0) === "-" || tokens[0].indexOf(":") >= 0)
            return "";
        return tokens[0];
    }

    function currentScope() {
        const v = Workspace.activeView;
        const f = filtersOf(v);
        const scope = { source: "gelbooru", sourceAlbumId: "", query: v.query.trim(), rating: f.rating,
                        media: f.media, sort: f.sort, seed: f.seed || 0 };
        if (f.postedFrom) scope.postedFrom = f.postedFrom;
        if (f.postedTo) scope.postedTo = f.postedTo;
        return scope;
    }

    // ---- network ----

    // One page of results; transient failures are retried inside SourceController.
    function fetchPage(tags, pageNumber, f, cb) {
        const ratings = f.rating.length < ratingChoices.length ? f.rating : undefined;
        const token = SourceController.search(tags, pageNumber, ratings);
        searchCallbacks[token] = cb;
    }

    // A newer search supersedes every outstanding one: their replies are never delivered.
    function cancelSearches() {
        for (const t of Object.keys(searchCallbacks))
            SourceController.cancel(Number(t));
        searchCallbacks = ({});
    }

    Connections {
        target: SourceController
        function onSearchFinished(token, ok, posts, total, message) {
            const cb = page.searchCallbacks[token];
            if (!cb) return;
            delete page.searchCallbacks[token];
            if (ok) cb({ posts: posts, total: total });
            else cb(null);
        }
        function onDateBoundsFinished(token, ok, bounds) {
            const cb = page.boundsCallbacks[token];
            if (!cb) return;
            delete page.boundsCallbacks[token];
            cb(ok, bounds);
        }
        function onSuggestionsReady(token, list) {
            if (token === page.suggestToken)
                page.suggestions = list;
        }
        function onSavedMatchFinished(token, ok, matched, id, label) {
            if (token !== page.savedToken) return;
            page.savedMatch = matched;
            page.savedId = id;
            page.savedLabel = label;
        }
        function onSaveSearchFinished(ok, status, conflict, id, label) {
            if (conflict) {
                page.savedMatch = true;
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
        }
        function onDeleteSavedFinished(id, ok) {
            if (!ok) return;
            page.savedMatch = false;
            page.savedId = "";
            page.savedLabel = "";
            Library.refreshSavedSearches();
        }
    }

    function windowKey(f) {
        return f.postedFrom + "|" + f.postedTo + "|" + MediaLogic.clientTimeZone();
    }

    // Resolve posted days to an id window (shared walk per range; failures are not kept).
    function resolveWindow(f, cb) {
        if (!f.postedFrom && !f.postedTo) { cb({}); return; }
        if (f.fromId !== undefined || f.toId !== undefined) {
            cb({ fromId: f.fromId, toId: f.toId });
            return;
        }
        const key = windowKey(f);
        let entry = windowCache[key];
        if (!entry || (entry.done && !entry.result && Date.now() - entry.at > 0)) {
            entry = { done: false, result: null, waiters: [], at: Date.now() };
            windowCache[key] = entry;
            const token = SourceController.dateBounds(f.postedFrom, f.postedTo);
            boundsCallbacks[token] = function (ok, bounds) {
                entry.done = true;
                if (ok) {
                    entry.result = {};
                    if (typeof bounds.fromId === "number") entry.result.fromId = bounds.fromId;
                    if (typeof bounds.toId === "number") entry.result.toId = bounds.toId;
                } else {
                    delete page.windowCache[key];
                }
                for (const w of entry.waiters) w(entry.result);
                entry.waiters = [];
            };
        }
        if (entry.done) cb(entry.result);
        else entry.waiters.push(cb);
    }

    function stagedDates(from, to) {
        if (!from && !to) return;
        if ((from && !MediaLogic.isCivilDate(from)) || (to && !MediaLogic.isCivilDate(to))) return;
        if (MediaLogic.rangeInverted(from, to)) return;
        resolveWindow({ postedFrom: from, postedTo: to }, function () {});
    }

    function load(viewId, query, f) {
        const id = ++requestId;
        paging = false;
        loading = true;
        error = "";
        batchError = "";
        exhausted = false;
        const dated = f.postedFrom || f.postedTo;
        resolvingDates = !!dated && f.fromId === undefined && f.toId === undefined;
        resolvingLabel = dated ? MediaLogic.postedSummary(f.postedFrom, f.postedTo).text : "";
        resolveWindow(f, function (window) {
            if (id !== requestId) return;
            resolvingDates = false;
            if (!window) {
                error = qsTr("Posted dates could not be resolved");
                loading = false;
                return;
            }
            const resolved = Object.assign({}, f, window);
            if (dated && (window.fromId !== undefined || window.toId !== undefined))
                Workspace.setApplied(viewId, appliedMap(query, resolved));
            const tags = upstreamQuery(query, resolved);
            Workspace.rememberResultTags(viewId, tags);
            Workspace.rememberResultPage(viewId, 0);
            Workspace.rememberResultsFilled(viewId, false);
            fetchPage(tags, 0, resolved, function (data) {
                if (id !== requestId) return;
                loading = false;
                if (!data) {
                    error = qsTr("Search failed");
                    return;
                }
                Workspace.rememberTotal(viewId, data.total === undefined ? 0 : data.total);
                const list = data.posts || [];
                const seen = {};
                for (const p of list) seen[p.id] = true;
                idSet = seen;
                Workspace.storePosts(list);
                posts = list;
                const filled = list.length < pageSize;
                exhausted = filled;
                Workspace.rememberResultsFilled(viewId, filled);
                Workspace.rememberResultPage(viewId, filled ? 0 : 1);
                settledKey = viewId + ":" + query;
            });
        });
    }

    function loadMore() {
        if (paging || loading || error !== "" || exhausted || posts.length === 0 || !ready)
            return;
        if (Date.now() - lastPageAt < 250) {
            gapTimer.restart();
            return;
        }
        const id = requestId;
        const viewId = page.viewId;
        const v = Workspace.activeView;
        const f = filtersOf(v);
        const pageNumber = Workspace.resultPage(viewId, posts.length, pageSize);
        const tags = Workspace.resultTagsFor(viewId) || upstreamQuery(v.query, f);
        paging = true;
        batchError = "";
        fetchPage(tags, pageNumber, f, function (data) {
            if (id !== requestId) return;
            paging = false;
            lastPageAt = Date.now();
            if (!data) {
                batchError = qsTr("Could not load more results");
                return;
            }
            Workspace.rememberTotal(viewId, data.total === undefined ? 0 : data.total);
            const fresh = [];
            const seen = idSet;
            for (const p of (data.posts || [])) {
                if (!seen[p.id]) {
                    seen[p.id] = true;
                    fresh.push(p);
                }
            }
            const filled = (data.posts || []).length < pageSize;
            exhausted = filled;
            Workspace.rememberResultsFilled(viewId, filled);
            if (!filled) Workspace.rememberResultPage(viewId, pageNumber + 1);
            if (fresh.length > 0) {
                Workspace.appendPosts(fresh);
                posts = posts.concat(fresh);
            }
        });
    }

    Timer {
        id: gapTimer
        interval: 250
        onTriggered: page.loadMore()
    }

    function retry() {
        if (posts.length === 0) {
            const v = Workspace.activeView;
            load(v.id, v.query, filtersOf(v));
        } else {
            batchError = "";
            loadMore();
        }
    }

    // ---- searching ----

    function restartSearch(id, query, f) {
        Selection.exit(id);
        suggestions = [];
        requestId++;
        cancelSearches();
        posts = [];
        idSet = ({});
        Workspace.storePosts([]);
        Workspace.resetProgress(id);
        error = "";
        batchError = "";
        exhausted = false;
        gallery.scrollToTop();
        searchHidden = false;
        floating = false;
        Workspace.setApplied(id, appliedMap(query, f));
        syncRow();
        refreshSaved();
        load(id, query, f);
    }

    function runSearch(draft, filters) {
        const id = viewId;
        const sort = ["Newest", "Oldest", "Highest score", "Random"].indexOf(filters.sort) >= 0 ? filters.sort : "Newest";
        const next = { rating: filters.rating, media: filters.media, sort: sort,
                       seed: sort === "Random" ? Math.floor(Math.random() * 10001) : 0,
                       postedFrom: filters.postedFrom || "", postedTo: filters.postedTo || "" };
        // Keep ids that were already resolved for the same days.
        const prev = currentFilters();
        if (prev.postedFrom === next.postedFrom && prev.postedTo === next.postedTo) {
            if (prev.fromId !== undefined) next.fromId = prev.fromId;
            if (prev.toId !== undefined) next.toId = prev.toId;
        }
        pending = next;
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
        const prev = currentFilters();
        const next = defaultFilters();
        if (keep) {
            next.rating = prev.rating; next.media = prev.media; next.sort = prev.sort; next.seed = prev.seed;
            next.postedFrom = prev.postedFrom; next.postedTo = prev.postedTo;
            if (prev.fromId !== undefined) next.fromId = prev.fromId;
            if (prev.toId !== undefined) next.toId = prev.toId;
        }
        pending = next;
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
        if (v.id === handledId && v.query === handledQuery)
            return;
        const switched = v.id !== handledId;
        handledId = v.id;
        handledQuery = v.query;
        if (switched)
            switchTo(v);
        else
            queryChanged(v);
    }

    function switchTo(v) {
        requestId++;
        cancelSearches();
        paging = false;
        loading = false;
        error = "";
        batchError = "";
        suggestions = [];
        acceptScroll = false;
        searchHidden = false;
        pending = null;
        const stored = Workspace.postsFor(v.id);
        const seen = {};
        for (const p of stored) seen[p.id] = true;
        idSet = seen;
        posts = stored;
        exhausted = stored.length > 0 && Workspace.resultsFilled(v.id);
        syncRow();
        refreshSaved();
        if (stored.length > 0) {
            restoreTimer.view = v;
            restoreTimer.restart();
        } else {
            gallery.scrollToTop();
            acceptScroll = true;
            load(v.id, v.query, filtersOf(v));
        }
    }

    function queryChanged(v) {
        // The query of the active view changed (tag action, back/forward, rename).
        const f = pending || filtersOf(v);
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
            page.floating = gallery.scrollTop > 24;
            page.acceptScroll = true;
        }
    }

    function syncRow() {
        const v = Workspace.activeView;
        const f = filtersOf(v);
        search.reset(v.query, { rating: f.rating, media: f.media, sort: f.sort },
                     { from: f.postedFrom, to: f.postedTo });
        gallery.scope = currentScope();
    }

    Connections {
        target: Workspace
        function onActiveViewChanged() { page.sync(); page.followViewer(); }
        function onPhaseChanged() { page.handledId = ""; page.sync(); }
    }

    Component.onCompleted: {
        SourceController.refreshStatus();
        if (Workspace.phase === "booting")
            Workspace.start();
        syncTracking();
        sync();
        forceActiveFocus();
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
                page.runSearch(query, page.defaultFilters());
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
            if (!page.ready || page.posts.length === 0 || page.loading)
                return;
            if (fill >= 0 && page.posts.length < fill) {
                if (!page.paging) page.loadMore();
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
        const index = posts.findIndex(p => p.id === viewPostId);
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
        if (!loneTag(Workspace.activeView.query || "")) return qsTr("Save search");
        if (tagCategory === "artist") return qsTr("Save artist");
        if (tagCategory === "character") return qsTr("Save character");
        return qsTr("Save search");
    }

    function appliedPayload() {
        const v = Workspace.activeView;
        const f = filtersOf(v);
        const out = { query: (v.query || "").trim() };
        if (f.rating.length < ratingChoices.length) out.rating = f.rating;
        if (f.media.length < mediaChoices.length) out.media = f.media;
        if (f.sort !== "Newest") out.sort = f.sort;
        if (f.postedFrom) out.postedFrom = f.postedFrom;
        if (f.postedTo) out.postedTo = f.postedTo;
        return out;
    }

    function refreshSaved() {
        if (savedToken) SourceController.cancel(savedToken);
        savedMatch = false;
        savedId = "";
        savedLabel = "";
        tagCategory = "";
        savedToken = SourceController.matchSaved(appliedPayload());
        const token = loneTag(Workspace.activeView.query || "");
        if (token) {
            SourceController.tagCategories([token], function (r) {
                if (!r.ok) return;
                const category = r.categories[token];
                if (category && loneTag(Workspace.activeView.query || "") === token)
                    page.tagCategory = category;
            });
        }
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
        const body = appliedPayload();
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

    function fetchSuggestions(value) {
        const last = (value.split(/\s+/).pop() || "").replace(/^-/, "");
        if (last.length < 2) {
            suggestions = [];
            SourceController.cancel(suggestToken);
            return;
        }
        suggestToken = SourceController.suggest(value);
    }

    // ---- progress and tile actions ----

    // Adding a post to the armed album from its tile counts as reviewing it.
    function markPost(post) {
        const index = posts.findIndex(p => p.id === post.id);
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
        const index = posts.findIndex(p => p.id === lastViewedId);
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
        const t = Selection.quickTarget(viewId);
        if (t.id && posts.length > 0)
            QuickAlbum.sync(t.id, posts.map(p => p.id));
    }
    onPostsChanged: syncTargetMembers()
    Connections {
        target: QuickAlbum
        function onEpochChanged() { page.syncTargetMembers(); }
    }
    Connections {
        target: Selection
        function onQuickChanged() { page.syncTargetMembers(); }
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
            if (!page.acceptScroll || page.viewing || !page.ready)
                return;
            const a = gallery.captureAnchor();
            Workspace.rememberGalleryScroll(gallery.scrollTop, a ? a.id : "", a ? a.offset : 0);
        }
    }

    function onScrolled(top) {
        if (!acceptScroll || viewing) {
            lastTop = top;
            return;
        }
        floating = top > 24;
        const locked = search.fieldFocused || search.menuOpen || gallery.selecting;
        searchHidden = !locked && top > lastTop && top > 100;
        lastTop = top;
        saveScroll.restart();
    }

    readonly property bool rowLocked: search.fieldFocused || search.menuOpen || gallery.selecting
    onRowLockedChanged: if (rowLocked) searchHidden = false

    // ---- layout ----

    readonly property real rowMargin: 26
    readonly property real rowTop: 10

    Gallery {
        id: gallery
        anchors.fill: parent
        visible: page.ready
        posts: page.posts
        source: "gelbooru"
        selectionKey: page.viewId
        viewId: page.viewId
        loading: page.loading || page.paging
        exhausted: page.exhausted
        errorText: page.error !== "" ? page.error : page.batchError
        emptyText: page.settledKey !== page.viewId + ":" + Workspace.activeView.query ? ""
                   : page.safeFilterEmpty ? qsTr("This filter has no General ratings, and this is a safe workspace.")
                   : qsTr("No results")
        headerHeight: page.rowTop + search.height + 14
        lastViewedId: page.viewerCovers ? "" : page.lastViewedId
        progressTracking: page.tracking
        frontierIndex: page.furthest > 0 && !page.viewerCovers ? page.furthest - 1 : -1
        totalCount: Workspace.activeView.total || 0
        onOpenPost: index => Workspace.showPost(page.posts[index].id)
        onLoadMore: page.loadMore()
        onRetry: page.retry()
        onScrolled: top => page.onScrolled(top)
        onAlbumAdded: post => page.markPost(post)
        onProgressRequested: post => {
            const index = page.posts.findIndex(p => p.id === post.id);
            if (index >= 0) Workspace.setProgress(page.viewId, index + 1);
        }
        onNotify: message => Toasts.show(message, { tone: "info" })
        enabled: !page.viewing
    }

    // Resolving posted days can take a few seconds the first time.
    Column {
        visible: page.resolvingDates && page.loading
        anchors.horizontalCenter: parent.horizontalCenter
        y: gallery.headerHeight + 40
        spacing: 10
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Finding posts from %1").arg(page.resolvingLabel)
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
        x: page.rowMargin
        y: page.searchHidden && !gallery.selecting ? -(height + 24) : page.rowTop
        width: page.width - 2 * page.rowMargin
        visible: page.ready && !page.viewerCovers
        floating: page.floating
        showDates: true
        suggestions: page.suggestions
        saved: page.savedMatch
        bookmarkLabel: page.bookmarkLabel
        selecting: gallery.selecting
        selectedCount: gallery.selectedCount
        allQuery: gallery.selection.allQuery && gallery.selection.excluded === 0
        z: 5
        Behavior on y { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }

        onQueryEdited: value => { suggestTimer.value = value; suggestTimer.restart(); }
        onSearch: (query, filters) => page.runSearch(query, filters)
        onBookmarkRequested: page.requestSaveSearch()
        onExitSelection: gallery.exitSelection()
        onSelectAllRequested: gallery.toggleSelectAll()
        onDeselectRequested: gallery.deselectAll()
        onAlbumRequested: anchor => gallery.bulkAlbum(anchor)
        onFavoriteRequested: gallery.bulkFavorite()
        onDownloadRequested: gallery.bulkDownload()
        onDatesStaged: (from, to) => page.stagedDates(from, to)
    }

    // Selection mode is a layer: Escape leaves it after any open popover.
    Connections {
        target: gallery
        function onSelectingChanged() {
            if (gallery.selecting)
                Layers.push(gallery, function () { gallery.exitSelection(); });
            else
                Layers.remove(gallery);
        }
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
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Adding to: %1").arg(page.quickTarget.name || "")
                    color: Theme.text
                    elide: Text.ElideRight
                    width: Math.min(implicitWidth, 220)
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                IconButton {
                    iconName: "x"
                    label: qsTr("Stop adding to this album")
                    iconSize: 14
                    implicitWidth: 24; implicitHeight: 24
                    anchors.verticalCenter: parent.verticalCenter
                    onClicked: Selection.clearQuickTarget(page.viewId)
                }
            }
        }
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
            item.source = "gelbooru";
            item.albumId = "";
            item.viewKey = Qt.binding(() => page.viewId);
            item.gallery = gallery;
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
        function onLoadMoreRequested() { page.loadMore(); }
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
