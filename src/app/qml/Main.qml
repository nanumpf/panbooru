import QtQuick
import QtQuick.Controls.Basic
import Qt.labs.platform as Platform
import Panbooru

ApplicationWindow {
    id: window
    width: 1280
    height: 800
    minimumWidth: 640
    minimumHeight: 420
    visible: true
    title: "Panbooru"
    color: Theme.background
    font.pixelSize: Theme.fontSize

    readonly property bool signedIn: ["boot", "login", "setup"].indexOf(Router.page) < 0

    // Native menu bar (PORT-PLAN 5.8). Cmd/Ctrl+W closes the active view or collection context
    // (the same action as the configurable Shift+W binding); Close Window moves to
    // Cmd/Ctrl+Shift+W, and closing the last view opens a blank one, so Cmd+W never quits.
    // Page actions (Select All, Deselect, Remove, Undo) carry no menu accelerator on purpose: a
    // native accelerator would swallow the key before the focused page or a text field sees it.
    // The items call Shortcuts.trigger(id) (signal `triggered(id)`) and text fields keep their own
    // select-all/undo.
    readonly property bool menuReady: signedIn && Workspace.phase === "ready"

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
                shortcut: "Ctrl+T"
                enabled: window.menuReady
                onTriggered: Shell.newSearch()
            }
            Platform.MenuItem {
                text: qsTr("Reopen Closed View")
                shortcut: "Ctrl+Shift+T"
                enabled: window.menuReady
                onTriggered: Shell.reopenClosed()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: qsTr("Close View")
                shortcut: "Ctrl+W"
                enabled: window.menuReady
                onTriggered: Shell.closeActive()
            }
            Platform.MenuItem {
                text: qsTr("Close Window")
                shortcut: "Ctrl+Shift+W"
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
                shortcut: "Ctrl+["
                enabled: window.menuReady
                onTriggered: Shell.back()
            }
            Platform.MenuItem {
                text: qsTr("Forward")
                shortcut: "Ctrl+]"
                enabled: window.menuReady
                onTriggered: Shell.forward()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: Shell.sidebarVisible ? qsTr("Hide Sidebar") : qsTr("Show Sidebar")
                shortcut: "Ctrl+\\"
                enabled: window.menuReady
                onTriggered: Shell.toggleSidebar()
            }
            Platform.MenuItem {
                text: window.visibility === Window.FullScreen ? qsTr("Exit Full Screen") : qsTr("Enter Full Screen")
                shortcut: Qt.platform.os === "osx" ? "Ctrl+Meta+F" : "F11"
                onTriggered: Shell.toggleFullscreen()
            }
        }
        Platform.Menu {
            title: qsTr("Go")
            Platform.MenuItem { text: qsTr("Explore"); shortcut: "Ctrl+1"; enabled: window.menuReady; onTriggered: Shell.go("explore") }
            Platform.MenuItem { text: qsTr("Albums"); shortcut: "Ctrl+2"; enabled: window.menuReady; onTriggered: Shell.go("albums") }
            Platform.MenuItem { text: qsTr("Favorites"); shortcut: "Ctrl+3"; enabled: window.menuReady; onTriggered: Shell.go("favorites") }
            Platform.MenuItem { text: qsTr("Saved Searches"); shortcut: "Ctrl+4"; enabled: window.menuReady; onTriggered: Shell.go("saved") }
            Platform.MenuSeparator {}
            Platform.MenuItem { text: qsTr("Settings"); shortcut: "Ctrl+,"; enabled: window.menuReady; onTriggered: Shell.go("settings") }
        }
    }

    // Boot: session probe, then setup state for a signed-out client.
    function boot() {
        Router.replace("boot");
        Api.callQuiet("GET", "/api/auth/session", undefined, function (r) {
            if (r.ok && r.data && r.data.authenticated) {
                Router.reset("explore");
                return;
            }
            Api.pageData("/setup", "", function (s) {
                const claimed = s.ok && s.data.page ? s.data.page.claimed : true;
                Router.reset(claimed ? "login" : "setup");
            });
        });
    }

    // Dev only: PANBOORU_KIT=1 shows the component gallery instead of the normal boot.
    readonly property bool kitMode: typeof panbooruKit === "string" && panbooruKit.length > 0

    Component.onCompleted: {
        Shell.window = window;
        if (!kitMode) boot();
    }

    Connections {
        target: Api
        function onUnauthorized() {
            if (window.signedIn)
                Router.reset("login");
        }
        function onServerUrlChanged() { if (!window.kitMode) window.boot(); }
    }

    Loader {
        id: pageLoader
        anchors.fill: parent
        source: {
            if (window.kitMode)
                return "pages/KitPage.qml";
            if (typeof panbooruViewerTest === "object" && panbooruViewerTest.query.length > 0)
                return "";
            switch (Router.page) {
            case "boot": return "pages/BootPage.qml";
            case "setup": return "pages/SetupPage.qml";
            case "login": return "pages/LoginPage.qml";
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
