import QtQuick
import QtQuick.Controls.Basic
import Qt.labs.platform as Platform
import Panbooru

ApplicationWindow {
    id: window
    width: 1280
    height: 800
    minimumWidth: 360
    minimumHeight: 420
    visible: true
    title: typeof panbooruDevLabel === "string" && panbooruDevLabel.length > 0
           ? "Panbooru (" + panbooruDevLabel + ")" : "Panbooru"
    color: Theme.background
    font.pixelSize: Theme.fontSize

    readonly property bool booted: Router.page !== "boot"

    // Native menu bar (PORT-PLAN 5.8). New, Reopen and Close View follow the configurable
    // bindings (browser-style defaults Cmd/Ctrl+T, Cmd/Ctrl+Shift+T, Cmd/Ctrl+W); Close Window
    // moves to Cmd/Ctrl+Shift+W, and closing the last view opens a blank one, so Cmd+W never quits.
    // Page actions (Select All, Deselect, Remove, Undo) carry no menu accelerator on purpose: a
    // native accelerator would swallow the key before the focused page or a text field sees it.
    // The items call Shortcuts.trigger(id) (signal `triggered(id)`) and text fields keep their own
    // select-all/undo.
    readonly property bool menuReady: booted && Workspace.phase === "ready"

    readonly property bool thumbnailsResizable: menuReady && !Shell.viewerCovers

    // "+" needs Shift on many layouts: Ctrl+= is Ctrl++ too (a menu item takes one shortcut).
    Shortcut {
        sequence: "Ctrl+="
        enabled: window.thumbnailsResizable && !Shortcuts.capturing
        onActivated: Shell.resizeThumbnails(1)
    }

    // While Settings records a shortcut, the menu gives up its accelerators: a native key
    // equivalent fires before any QML key handler and would swallow the combination.
    function accel(sequence) {
        return Shortcuts.capturing ? "" : sequence;
    }

    function editAction(id) {
        const item = window.activeFocusItem;
        if (item && Shortcuts.isTextFocused()) {
            if (id === "select-all" && item.selectAll) { item.selectAll(); return; }
            if (id === "undo" && item.undo) { item.undo(); return; }
            if (id === "deselect" && item.deselect) { item.deselect(); return; }
        }
        if (id === "undo" && Library.removalId) { Library.undoRemoval(); return; }
        Shortcuts.trigger(id);
    }

    Platform.MenuBar {
        Platform.Menu {
            title: qsTr("File")
            Platform.MenuItem {
                text: qsTr("New View")
                // Follows the configurable binding (default Cmd/Ctrl+T); a bare key gets none.
                shortcut: Shortcuts.revision >= 0 ? window.accel(Shortcuts.sequence("new-search")) : ""
                enabled: window.menuReady
                onTriggered: Shell.newSearch()
            }
            Platform.MenuItem {
                text: qsTr("Reopen Closed View")
                shortcut: Shortcuts.revision >= 0 ? window.accel(Shortcuts.sequence("reopen")) : ""
                enabled: window.menuReady
                onTriggered: Shell.reopenClosed()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: qsTr("Close View")
                shortcut: Shortcuts.revision >= 0 ? window.accel(Shortcuts.sequence("close")) : ""
                enabled: window.menuReady
                onTriggered: Shell.closeActive()
            }
            Platform.MenuItem {
                text: qsTr("Close Window")
                shortcut: window.accel("Ctrl+Shift+W")
                onTriggered: window.close()
            }
        }
        Platform.Menu {
            title: qsTr("Edit")
            Platform.MenuItem { text: qsTr("Undo"); enabled: window.menuReady; onTriggered: window.editAction("undo") }
            Platform.MenuSeparator {}
            Platform.MenuItem { text: qsTr("Select All"); enabled: window.menuReady; onTriggered: window.editAction("select-all") }
            Platform.MenuItem { text: qsTr("Deselect All"); enabled: window.menuReady; onTriggered: window.editAction("deselect") }
            Platform.MenuSeparator {}
            Platform.MenuItem { text: qsTr("Remove from Collection"); enabled: window.menuReady; onTriggered: window.editAction("remove") }
        }
        Platform.Menu {
            title: qsTr("View")
            Platform.MenuItem {
                text: qsTr("Back")
                shortcut: window.accel("Ctrl+[")
                enabled: window.menuReady && Shell.canGoBack
                onTriggered: Shell.back()
            }
            Platform.MenuItem {
                text: qsTr("Forward")
                shortcut: window.accel("Ctrl+]")
                enabled: window.menuReady && Shell.canGoForward
                onTriggered: Shell.forward()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: Shell.sidebarVisible ? qsTr("Hide Sidebar") : qsTr("Show Sidebar")
                shortcut: window.accel("Ctrl+\\")
                enabled: window.menuReady
                onTriggered: Shell.toggleSidebar()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: qsTr("Larger thumbnails")
                shortcut: window.accel("Ctrl++")
                enabled: window.thumbnailsResizable
                onTriggered: Shell.resizeThumbnails(1)
            }
            Platform.MenuItem {
                text: qsTr("Smaller thumbnails")
                shortcut: window.accel("Ctrl+-")
                enabled: window.thumbnailsResizable
                onTriggered: Shell.resizeThumbnails(-1)
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: window.visibility === Window.FullScreen ? qsTr("Exit Full Screen") : qsTr("Enter Full Screen")
                shortcut: window.accel(Qt.platform.os === "osx" ? "Ctrl+Meta+F" : "F11")
                onTriggered: Shell.toggleFullscreen()
            }
        }
        Platform.Menu {
            title: qsTr("Go")
            Platform.MenuItem { text: qsTr("Explore"); shortcut: window.accel("Ctrl+1"); enabled: window.menuReady; onTriggered: Shell.go("explore") }
            Platform.MenuItem { text: qsTr("Albums"); shortcut: window.accel("Ctrl+2"); enabled: window.menuReady; onTriggered: Shell.go("albums") }
            Platform.MenuItem { text: qsTr("Favorites"); shortcut: window.accel("Ctrl+3"); enabled: window.menuReady; onTriggered: Shell.go("favorites") }
            Platform.MenuItem { text: qsTr("Saved Searches"); shortcut: window.accel("Ctrl+4"); enabled: window.menuReady; onTriggered: Shell.go("saved") }
            Platform.MenuSeparator {}
            Platform.MenuItem { text: qsTr("Settings"); shortcut: window.accel("Ctrl+,"); enabled: window.menuReady; onTriggered: Shell.go("settings") }
        }
    }

    // Boot: there is no sign-in. Go straight to the library; the shell shows the workspace picker
    // until a workspace is open.
    function boot() {
        Router.reset("explore");
    }

    // Dev only: PANBOORU_KIT=1 shows the component gallery instead of the normal boot;
    // PANBOORU_KIT=tasks shows the background-task gallery with simulated progress.
    readonly property bool kitMode: typeof panbooruKit === "string" && panbooruKit.length > 0

    Component.onCompleted: {
        Shell.window = window;
        if (!kitMode) boot();
    }

    Loader {
        id: pageLoader
        anchors.fill: parent
        source: {
            if (window.kitMode)
                return panbooruKit === "tasks" ? "pages/TasksKitPage.qml" : "pages/KitPage.qml";
            if (typeof panbooruViewerTest === "object" && panbooruViewerTest.query.length > 0)
                return "";
            switch (Router.page) {
            case "boot": return "pages/BootPage.qml";
            default: return "AppShell.qml";
            }
        }
    }

    // Dev only: PANBOORU_VIEWER_TEST=<query> shows the viewer over loaded search results.
    Loader {
        anchors.fill: parent
        active: typeof panbooruViewerTest === "object" && panbooruViewerTest.query.length > 0
        source: "viewer/ViewerHarness.qml"
    }

    Toaster {}
}
