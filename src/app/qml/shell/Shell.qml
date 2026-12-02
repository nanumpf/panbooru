pragma Singleton
import QtQuick
import Panbooru

// Shell-level actions shared by the sidebar, the native menus and keyboard shortcuts.
// Pages can call these too (Shell.newSearch(), Shell.go("settings"), ...).
QtObject {
    id: root

    property bool sidebarVisible: true
    /** Window-wide layer above the sidebar that pages put the viewer in (set by AppShell). */
    property Item viewerHost: null
    /** Set by Main.qml to the window; used by the View menu. */
    property var window: null

    /** Pages with a search field focus it when this fires. */
    signal focusSearchRequested()

    function go(page, params) {
        if (Router.page === page && page !== "album")
            return;
        Router.go(page, params);
    }

    function toggleSidebar() { sidebarVisible = !sidebarVisible; }

    function newSearch() {
        Workspace.startSearch();
        if (Router.page !== "explore")
            Router.go("explore");
        focusSearchRequested();
    }

    function activateView(id) {
        Workspace.chooseView(id);
        if (Router.page !== "explore")
            Router.go("explore");
    }

    function openAlbumPage(id) {
        Library.openAlbum(id, function () { Router.go("album", { id: id }); });
    }

    function activateAlbum(id) {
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
            focusSearchRequested();
    }

    /** Return to the most recent history entry that still exists, else Explore. */
    function returnToPrevious() {
        while (Router.history.length > 0) {
            Router.back();
            if (Router.page === "album" && Router.params.id && !Library.albumById(Router.params.id))
                continue;
            if (Router.page === "album" && !Library.isTemporary(Router.params.id) && !Library.isPinned(Router.params.id))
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
            Library.openAlbum(r.id, function (ok) {
                if (ok) Router.go("album", { id: r.id });
            });
        }
    }

    function back() {
        if (Router.page === "explore" && Workspace.canGoBack)
            Workspace.back();
        else
            Router.back();
    }

    function forward() {
        if (Router.page === "explore" && Workspace.canGoForward)
            Workspace.forward();
    }

    function toggleFullscreen() {
        if (!window) return;
        window.visibility = window.visibility === Window.FullScreen ? Window.Windowed
                                                                      : Window.FullScreen;
    }
}
