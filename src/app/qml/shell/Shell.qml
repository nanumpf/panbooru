pragma Singleton
import QtQuick
import Panbooru

// Shell-level actions shared by the sidebar, the native menus and keyboard shortcuts.
// Pages can call these too (Shell.newSearch(), Shell.go("settings"), ...).
QtObject {
    id: root

    property bool sidebarVisible: true
    /** Phone layout below this window width (logical pixels); width only, never the platform,
        so a wide Android window (DeX, tablet) keeps the desktop layout. docs/features/phone-layout.md */
    readonly property int compactBreakpoint: 700
    readonly property bool compact: window !== null && window !== undefined
                                    && window.width < compactBreakpoint
    /** Android at any width (a test can set it): fingers. */
    property bool android: Qt.platform.os === "android"
    /** Meant for fingers, also where the window is wide enough for the desktop layout. */
    readonly property bool touch: compact || android

    /** The sidebar toggle / back / forward pill (NavPill) at the left of every page's top row: not
        in a window too narrow to fit it next to a search field. */
    readonly property bool navPill: window !== null && window !== undefined
                                    && window.width >= 480
    /** Three 30 px buttons and 4 px around them. */
    readonly property int navPillWidth: 98
    /** Room a page's top row leaves at its left for the pill. */
    readonly property int navInset: navPill ? navPillWidth + 6 : 0
    /** The same for a title: text needs more room beside the pill than a field or a button. */
    readonly property int titleInset: navPill ? navPillWidth + 14 : 0
    /** Left and right margin of a page's top row; the pill starts there too. */
    readonly property int pageMargin: compact ? 12 : 26

    /// Height of the on-screen keyboard in item units (0 when none is up). Android reports the
    /// keyboard rectangle in physical pixels.
    readonly property real keyboardHeight: {
        if (!Qt.inputMethod.visible)
            return 0;
        const h = Qt.inputMethod.keyboardRectangle.height;
        if (Qt.platform.os !== "android")
            return h;
        const screen = window && window.screen ? window.screen : null;
        return screen ? h / screen.devicePixelRatio : h;
    }
    /** Compact only: the sidebar is in a drawer (AppShell), open while this is true. */
    property bool drawerOpen: false
    /** What the sidebar toggle hides: the sidebar in its place, or its drawer. */
    readonly property bool sidebarShown: compact ? drawerOpen : sidebarVisible
    onCompactChanged: if (!compact) drawerOpen = false

    function openDrawer() { if (compact) drawerOpen = true; }
    function closeDrawer() { drawerOpen = false; }
    /** Window-wide layer above the sidebar that pages put the viewer in (set by AppShell). */
    property Item viewerHost: null
    /** True while an open viewer hides everything under it (set by Viewer). AppShell turns the
        sidebar and the page off meanwhile: the viewer's pointer handlers only take passive grabs,
        and Qt still hands a press they leave to the handlers underneath (New search, tiles). */
    property bool viewerCovers: false
    /** The gallery whose tile is under the pointer (null when none): AppShell sends it the
        favorite / album / download keys, so they reach the hovered tile wherever focus is. */
    property Item keyGallery: null
    /** The gallery shown last (null when it is gone; check that it is visible): AppShell sends it
        the slideshow key. */
    property Item gallery: null
    /** A post that opens in the viewer as soon as its new view has loaded it ({view, query, id}, or null). */
    property var awaitedPost: null
    function openFoundPost(id) {
        const view = Workspace.newPostView(id, false);
        awaitedPost = view !== "" ? { view: view, query: Workspace.activeView.query, id: id } : null;
        go("explore");
    }

    /** Set by Main.qml to the window; used by the View menu. */
    property var window: null

    /** Pages with a search field focus it when this fires. A page that is not ready yet (or
        not created yet) takes it later: it clears `searchFocusPending` when it has focused. */
    signal focusSearchRequested()
    property bool searchFocusPending: false

    function requestSearchFocus() {
        searchFocusPending = true;
        focusSearchRequested();
    }

    function go(page, params) {
        closeDrawer();
        if (Router.page === page && page !== "album")
            return;
        Router.go(page, params);
    }

    function toggleSidebar() {
        if (compact)
            drawerOpen = !drawerOpen;
        else
            sidebarVisible = !sidebarVisible;
    }

    /** Larger (positive) or smaller thumbnails, in steps of 15 px within Settings' range. */
    function resizeThumbnails(steps) {
        Prefs.rowHeight = Math.max(110, Math.min(300, Prefs.rowHeight + 15 * steps));
    }

    function newSearch() {
        closeDrawer();
        Workspace.startSearch();
        if (Router.page !== "explore")
            Router.go("explore");
        requestSearchFocus();
    }

    function activateView(id) {
        closeDrawer();
        Workspace.chooseView(id);
        if (Router.page !== "explore")
            Router.go("explore");
    }

    function openAlbumPage(id) {
        closeDrawer();
        Library.openAlbum(id, function () { Router.go("album", { id: id }); });
    }

    function activateAlbum(id) {
        closeDrawer();
        if (Router.page === "album" && Router.params.id === id)
            return;
        // Navigate immediately; the open call only updates the sidebar entry.
        Library.openAlbum(id);
        Router.go("album", { id: id });
    }

    function closeView(id) {
        const wasActive = Router.page === "explore" && Workspace.activeId === id;
        Workspace.removeView(id);
        if (Router.page !== "explore" && Workspace.activeId === "")
            return;
        if (wasActive && Workspace.viewCount === 0)
            requestSearchFocus();
    }

    /** False for an album that was deleted or closed (neither temporary nor pinned). */
    function pageOpen(page, params) {
        if (page !== "album")
            return true;
        if (params.id && !Library.albumById(params.id))
            return false;
        return Library.isTemporary(params.id) || Library.isPinned(params.id);
    }

    /** Leave the current page, all its searches included, for the most recent entry that still
        exists, else Explore. */
    function returnToPrevious() {
        const page = Router.page;
        const id = Router.params.id;
        while (Router.history.length > 0) {
            Router.drop();
            if (Router.page === page && Router.params.id === id)
                continue;
            if (!pageOpen(Router.page, Router.params))
                continue;
            return;
        }
        Router.reset("explore");
    }

    function closeTemporary(id) {
        const active = Router.page === "album" && Router.params.id === id;
        Workspace.closeTemporaryAlbum(id);
        Library.closeAlbum(id, function (ok) {
            if (ok && active)
                root.returnToPrevious();
        });
    }

    /** Close binding (default Cmd/Ctrl+W): close the active view or collection context. */
    function closeActive() {
        switch (Router.page) {
        case "explore":
            closeView(Workspace.activeId);
            break;
        case "album": {
            const id = Router.params.id;
            if (Library.isTemporary(id)) closeTemporary(id);
            else returnToPrevious();
            break;
        }
        case "favorites":
        case "albums":
        case "saved":
        case "settings":
            returnToPrevious();
            break;
        }
    }

    /** Reopen binding (default Cmd/Ctrl+Shift+T): reopen the last closed view or temporary album. */
    function reopenClosed() {
        const r = Workspace.reopenClosed();
        if (r.kind === "view") {
            if (Router.page !== "explore")
                Router.go("explore");
        } else if (r.kind === "album") {
            Library.openAlbum(r.id, function (exists) {
                if (exists) Router.go("album", { id: r.id });
            });
        }
    }

    // Back and forward walk two histories in the order their steps happened: the pages (Router,
    // which includes each album and Favorites search) and, on Explore, the views' queries
    // (Workspace). Router's entries say how many queries there were when their page was left, so
    // back() knows which step is newer. Each back step records which history it used ("page" or
    // "view"), so forward retraces them in reverse order. Any new navigation (Router.go, a new
    // query) clears that history's forward entries, and with them this record, as a browser does.
    property var _forwardSteps: []
    property bool _stepping: false

    readonly property bool canGoBack: (Router.page === "explore" && Workspace.canGoBack)
                                      || openHistoryLength() > 0
    readonly property bool canGoForward: openForward().steps > 0

    /** Whether a history entry is the page already shown, with the same search. */
    function samePage(entry) {
        return entry.page === Router.page && entry.params.id === Router.params.id
            && JSON.stringify(entry.params.search) === JSON.stringify(Router.params.search);
    }

    /** How many history entries are left without the newest ones whose page was closed meanwhile (a
        deleted or closed album), and the ones that would then lead to the page already shown. */
    function openHistoryLength() {
        const history = Router.history;
        let skipped = false;
        let length = history.length;
        for (; length > 0; --length) {
            const last = history[length - 1];
            if (!pageOpen(last.page, last.params))
                skipped = true;
            else if (!skipped || !samePage(last))
                break;
        }
        return length;
    }

    /** The same going forward: how many forward steps and pages (Router.future) are left without
        the next ones that lead nowhere; `views` of those are Workspace's (a closed view's). */
    function openForward() {
        const future = Router.future;
        let skipped = false;
        let pages = future.length;
        let steps = _forwardSteps.length;
        let views = 0;
        for (; steps > 0; --steps) {
            if (_forwardSteps[steps - 1] === "view") {
                if (views < Workspace.forwardSkipped)
                    ++views;
                else if (Router.page === "explore" && Workspace.canGoForward)
                    break;
            } else if (pages > 0) {
                const next = future[pages - 1];
                if (!pageOpen(next.page, next.params))
                    skipped = true;
                else if (!skipped || !samePage(next))
                    break;
                --pages;
            }
        }
        return { steps: steps, pages: pages, views: views };
    }

    function back() {
        _stepping = true;
        const length = openHistoryLength();
        const queries = length > 0 ? Router.history[length - 1].queries : 0;
        if (Router.page === "explore" && Workspace.backLength > queries) {
            Workspace.back();
            _forwardSteps = _forwardSteps.concat(["view"]);
        } else {
            while (Router.history.length > length)
                Router.dropBack();
            if (Router.back())
                _forwardSteps = _forwardSteps.concat(["page"]);
        }
        _stepping = false;
    }

    function forward() {
        _stepping = true;
        const left = openForward();
        while (Router.future.length > left.pages)
            Router.dropForward();
        if (left.steps > 0) {
            if (_forwardSteps[left.steps - 1] === "view")
                Workspace.forward();
            else {
                Workspace.dropForward(left.views);
                Router.forward();
            }
        }
        _forwardSteps = _forwardSteps.slice(0, Math.max(0, left.steps - 1));
        _stepping = false;
    }

    property Connections _pages: Connections {
        target: Router
        function onNavigated() {
            if (!root._stepping && Router.future.length === 0)
                root._forwardSteps = [];
        }
    }

    property Connections _views: Connections {
        target: Workspace
        function onHistoryChanged() {
            if (!root._stepping && !Workspace.canGoForward)
                root._forwardSteps = [];
        }
    }

    function toggleFullscreen() {
        if (!window) return;
        window.visibility = window.visibility === Window.FullScreen ? Window.Windowed
                                                                      : Window.FullScreen;
    }
}
