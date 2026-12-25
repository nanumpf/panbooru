import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Signed-in shell: sidebar on the left, the routed page on the right, the workspace picker when
// no workspace is held, and the global keys (Escape layering, new/reopen/close view, undo).
FocusScope {
    id: shell
    focus: true

    readonly property bool ready: Workspace.phase === "ready"

    Component.onCompleted: {
        Library.start();
        if (Workspace.phase === "booting")
            Workspace.start();
        if (typeof panbooruStartPage === "string" && panbooruStartPage.length > 0)
            Qt.callLater(function () {
                const parts = panbooruStartPage.split("#");
                Router.replace(parts[0], parts.length > 1 ? { section: parts[1] } : {});
            });
        forceActiveFocus();
    }
    Component.onDestruction: Library.stop()

    // Keep keyboard focus inside the shell when nothing else holds it.
    Connections {
        target: shell.Window.window
        function onActiveFocusItemChanged() {
            if (shell.Window.window && !shell.Window.window.activeFocusItem)
                shell.forceActiveFocus();
        }
    }

    // Dev only (PANBOORU_AUTO_WORKSPACE=1): skip the picker for screenshots and scripted runs. A
    // workspace created here is a safe one, like the picker's default.
    Connections {
        enabled: typeof panbooruAutoWorkspace === "string" && panbooruAutoWorkspace.length > 0
        target: Workspace
        function onWorkspacesChanged() {
            if (Workspace.phase !== "picker" || Workspace.busy)
                return;
            const first = Workspace.workspaces[0];
            if (first) Workspace.openWorkspace(first.id);
            else if (Workspace.workspaces.length === 0) Workspace.createWorkspace("Dev", true);
        }
    }

    Connections {
        target: Workspace
        function onNotice(message) { Toasts.show(message, { tone: "info" }); }
        function onWorkspaceEntered() { Library.refresh(); }
    }

    // Failures are reported by whoever started the download; successes are announced here.
    Connections {
        target: Downloads
        function onDownloadFinished(id, ok, path, message) {
            if (!ok)
                return;
            let name = String(path).split(/[\\/]/).pop();
            if (name.length > 48)
                name = name.slice(0, 22) + "…" + name.slice(-22);
            Toasts.show(qsTr("Downloaded %1").arg(name), {
                id: "download-" + id,
                action: {
                    label: Qt.platform.os === "osx" ? qsTr("Show in Finder") : qsTr("Show in folder"),
                    run: function () { Downloads.reveal(id); }
                }
            });
        }
    }

    Keys.onPressed: event => {
        if (Shortcuts.matches(event, "dismiss")) {
            if (Layers.closeTop())
                event.accepted = true;
            return;
        }
        if (!shell.ready)
            return;
        if (Shortcuts.matches(event, "new-search")) Shell.newSearch();
        else if (Shortcuts.matches(event, "reopen")) Shell.reopenClosed();
        else if (Shortcuts.matches(event, "close")) Shell.closeActive();
        else if (Shortcuts.matches(event, "undo") && Library.removalId) Library.undoRemoval();
        else if (event.matches(StandardKey.Paste) && !Shortcuts.isTextFocused()) {
            if (!ImageLookup.paste())
                return;
        }
        else if (Shell.keyGallery && Shell.keyGallery.actionKey(event)) {}
        else if (event.isAutoRepeat || !Shortcuts.matches(event, "slideshow") || !Shell.gallery
                 || !Shell.gallery.visible || !Shell.gallery.startSlideshow()) return;
        event.accepted = true;
    }

    // Mouse side buttons and Android's Back key. Back first closes the top layer (the viewer, a
    // popover), like Escape, and only then goes back; Forward always goes forward. With nothing to
    // close or go back to, Android's Back is left to Android (the app goes to the background).
    // Without a workspace there is no history, but the picker's dialogs still close; the picker
    // itself does not, and would keep Back from Android.
    MouseNavigation {
        window: shell.Window.window
        backAvailable: Layers.depth > 0 || (shell.ready && Shell.canGoBack)
        backToSystem: Workspace.phase === "picker"
        onBack: {
            if (!Layers.closeTop() && shell.ready)
                Shell.back();
        }
        onForward: if (shell.ready) Shell.forward()
    }

    // Two-finger trackpad swipe: back and forward. Off in the viewer (a swipe there changes the
    // post) and while anything that Escape closes, or a popup or dialog, is open.
    SwipeNavigation {
        id: swipeNavigation
        window: shell.Window.window
        enabled: shell.ready && !Shell.viewerCovers && Layers.depth === 0 && !shell.popupFocused
        canGoBack: Shell.canGoBack
        canGoForward: Shell.canGoForward
        onBack: Shell.back()
        onForward: Shell.forward()
    }
    readonly property bool popupFocused: {
        const overlay = shell.Overlay.overlay;
        for (let item = shell.Window.activeFocusItem; item && overlay; item = item.parent) {
            if (item === overlay)
                return true;
        }
        return false;
    }

    Rectangle { anchors.fill: parent; color: Theme.background }

    // Outside the system bars and display cutouts (Android draws the app edge to edge; on
    // desktop the margins are 0).
    RowLayout {
        anchors.fill: parent
        anchors.topMargin: shell.SafeArea.margins.top
        anchors.bottomMargin: shell.SafeArea.margins.bottom
        anchors.leftMargin: shell.SafeArea.margins.left
        anchors.rightMargin: shell.SafeArea.margins.right
        spacing: 0

        // Desktop: the sidebar's place in the row. In compact the same Sidebar moves into the
        // drawer below, so its state (scroll, album section height) carries over.
        // Hidden and shown like the viewer's info panel: `open` runs from 0 to 1, the page follows
        // the slot's width and the sidebar slides with its right edge. A drag of that edge is
        // followed at once.
        Item {
            id: sidebarSlot
            objectName: "sidebarSlot"
            property real open: Shell.sidebarVisible ? 1 : 0
            Behavior on open {
                NumberAnimation { duration: Motion.reduced ? 0 : 200; easing.type: Easing.OutCubic }
            }
            Layout.fillHeight: true
            Layout.preferredWidth: Math.round(Prefs.sidebarWidth * open)
            // Above the content: the sidebar's width handle reaches 6 px past its edge, and under
            // the content that half showed the resize cursor but the press went to the page.
            z: 1
            visible: !Shell.compact && open > 0 && shell.ready
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            enabled: !Shell.viewerCovers

            Loader {
                anchors.fill: parent
                active: shell.ready
                source: {
                    switch (Router.page) {
                    case "albums": return "pages/AlbumsPage.qml";
                    case "album": return "pages/AlbumPage.qml";
                    case "favorites": return "pages/FavoritesPage.qml";
                    case "saved": return "pages/SavedPage.qml";
                    case "settings": return "pages/SettingsPage.qml";
                    default: return "pages/ExplorePage.qml";
                    }
                }
                onLoaded: if (item && item.hasOwnProperty("params")) item.params = Qt.binding(() => Router.params)
            }

            // Centred on the pages' top rows (32 px down), at their left margin.
            NavPill {
                x: Shell.pageMargin
                y: 13
                visible: Shell.navPill && shell.ready && !Shell.viewerCovers
            }

            SwipeArrow {
                anchors.fill: parent
                direction: swipeNavigation.direction
                progress: swipeNavigation.progress
            }

            Spinner {
                anchors.centerIn: parent
                visible: Workspace.phase === "booting"
            }

            LookupDropZone {
                anchors.fill: parent
                enabled: shell.ready && !Shell.viewerCovers
            }
        }
    }

    Sidebar {
        id: sidebar
        objectName: "sidebar"
        parent: Shell.compact ? drawer.contentItem : sidebarSlot
        // Its full width at any point of the slide, so nothing in it is laid out again. Not placed
        // by the slot's width, which follows a drag of the edge only with the next layout.
        x: Shell.compact ? 0 : sidebarSlot.Layout.preferredWidth - Prefs.sidebarWidth
        width: Shell.compact && parent ? parent.width : Prefs.sidebarWidth
        height: parent ? parent.height : 0
        visible: shell.ready
        // Under the viewer on desktop; the compact drawer opens above it.
        enabled: Shell.compact || !Shell.viewerCovers
    }

    // Compact (phone) layout: the sidebar slides in from the left, from the pill's toggle, a
    // MenuButton or a swipe from the left edge. Shell.drawerOpen is the state; Back and Escape
    // close it through Layers.
    Drawer {
        id: drawer
        edge: Qt.LeftEdge
        width: Math.min(shell.width * 0.85, 360)
        // Full window: the paddings below keep the content off the system bars.
        height: parent ? parent.height : shell.height
        // Not over the viewer: a swipe from its left edge goes to the previous post.
        interactive: Shell.compact && shell.ready && !Shell.viewerCovers
        topPadding: parent ? parent.SafeArea.margins.top : 0 // the overlay's; the drawer's own would loop
        bottomPadding: parent ? parent.SafeArea.margins.bottom : 0
        leftPadding: parent ? parent.SafeArea.margins.left : 0
        rightPadding: 0
        background: Rectangle { color: Theme.background }

        // The same slide as the desktop sidebar's (sidebarSlot).
        component Slide: NumberAnimation {
            property: "position"
            duration: Motion.reduced ? 0 : 200
            easing.type: Easing.OutCubic
        }
        enter: Transition { Slide {} }
        exit: Transition { Slide {} }

        // Set while the drawer itself reports a change (a click beside it, a swipe): a second
        // open() or close() from here would end its slide at once.
        property bool reporting: false
        function report(open) {
            reporting = true;
            Shell.drawerOpen = open;
            reporting = false;
        }
        onAboutToShow: report(true)
        onAboutToHide: report(false)
        onOpened: Layers.push(drawer, () => Shell.closeDrawer())
        onClosed: {
            Layers.remove(drawer);
            const item = focusTaken;
            focusTaken = null;
            if (item)
                item.forceActiveFocus();
        }

        // What took the focus while the drawer slid out (New search's field). Once it is out, Qt
        // gives the focus back to what had it before the drawer opened; onClosed undoes that.
        property Item focusTaken: null
        Connections {
            target: shell.Window.window
            function onActiveFocusItemChanged() {
                const item = shell.Window.window.activeFocusItem;
                if (drawer.visible && !Shell.drawerOpen && !drawer.activeFocus)
                    drawer.focusTaken = item !== shell.Window.window.contentItem ? item : null;
            }
        }

        Connections {
            target: Shell
            function onDrawerOpenChanged() {
                if (drawer.reporting)
                    return;
                if (Shell.drawerOpen && !drawer.visible) drawer.open();
                else if (!Shell.drawerOpen && drawer.visible) drawer.close();
            }
        }
    }

    // The viewer overlay: above the sidebar and the page, below the workspace picker.
    Item {
        id: viewerHost
        anchors.fill: parent
        Component.onCompleted: Shell.viewerHost = viewerHost
        Component.onDestruction: if (Shell.viewerHost === viewerHost) Shell.viewerHost = null
    }

    LookupDialog {}

    WorkspacePicker {}
}
