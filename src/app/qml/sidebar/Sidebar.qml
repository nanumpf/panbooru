import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// The sidebar (UI Decisions sections 7, 8, 11, 12, 13): brand, New search, exploration views,
// resizable album section, fixed destinations, task bar. Width and album height persist in Prefs.
Item {
    id: root

    readonly property string dropMime: "application/x-panbooru-posts"
    readonly property var destinations: [
        { page: "albums", label: qsTr("Albums"), icon: "book-image" },
        { page: "favorites", label: qsTr("Favorites"), icon: "heart" },
        { page: "saved", label: qsTr("Saved searches"), icon: "saved" },
        { page: "settings", label: qsTr("Settings"), icon: "settings" }
    ]
    property string dropTarget: ""
    property var categories: ({})
    readonly property int fixedBelow: destinations.length * 35 + 14 + (Library.taskVisible ? 50 : 0)
    readonly property real albumCeiling: Math.max(70, height - 78 - 56 - 85 - 12 - 28 - 40 - fixedBelow)

    width: Prefs.sidebarWidth
    focus: false

    Rectangle {
        anchors.fill: parent
        color: "#101115"
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#22242b" }
    }

    // ---------- helpers ----------
    function viewTitle(query) {
        const t = String(query || "").trim().replace(/_/g, " ");
        return t || qsTr("Untitled search");
    }

    // `{cat ~ dog}` and `~cat` name "cat"; meta-tags name nothing.
    function firstTag(query) {
        return QuerySyntax.leadingTag(String(query || ""));
    }

    function viewIconColor(query, active) {
        const tag = firstTag(query);
        const cat = tag ? categories[tag] : "";
        const colors = { artist: Theme.red, character: Theme.green, copyright: Theme.pink,
                         metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99" };
        return cat && colors[cat] ? colors[cat] : (active ? "#f1f1f7" : "#a5a9b4");
    }

    function viewIcon(query) {
        const cat = categories[firstTag(query)];
        return cat === "artist" ? "artist" : cat === "character" ? "character" : "search";
    }

    property var pendingTags: []

    function requestCategory(query) {
        const tag = firstTag(query);
        if (tag && !(tag in categories) && pendingTags.indexOf(tag) < 0) {
            pendingTags = pendingTags.concat([tag]);
            lookupTimer.restart();
        }
    }

    Timer {
        id: lookupTimer
        interval: 150
        onTriggered: {
            const names = root.pendingTags;
            root.pendingTags = [];
            if (names.length === 0)
                return;
            // SourceController.tagCategories(names, cb): cb({ok, categories: {tagName: category}}).
            SourceController.tagCategories(names, function (r) {
                const found = r && r.ok ? r.categories : {};
                const next = Object.assign({}, root.categories);
                for (const n of names)
                    next[n] = (found && found[n]) || "general";
                root.categories = next;
            });
        }
    }

    function coverFace(album) {
        const cover = album.cover;
        if (!cover) return null;
        return (cover.saved ? (cover.slots || [])[0] : (cover.firstItems || [])[0]) || null;
    }
    function coverSrc(album) {
        const cover = album.cover;
        if (!cover) return "";
        const ref = cover.saved ? (cover.slots || [])[0] : (cover.firstItems || [])[0];
        if (!ref || ref.available === false || !ref.src) return "";
        return Api.image(ref.src);
    }

    function dropped(drop, target) {
        let raw = "";
        if (drop.hasText || drop.formats.indexOf(dropMime) >= 0)
            raw = drop.formats.indexOf(dropMime) >= 0 ? drop.getDataAsString(dropMime) : drop.text;
        if (!raw || raw.charAt(0) !== "[")
            return;
        let posts = [];
        try { posts = JSON.parse(raw); } catch (e) { return; }
        if (!Array.isArray(posts) || posts.length === 0)
            return;
        drop.accept(Qt.CopyAction);
        Library.addPosts(target, posts, function (ok, total) {
            const where = target === "favorites" ? qsTr("Favorites")
                        : (Library.albumById(target) || { name: qsTr("album") }).name;
            if (ok === total)
                Toasts.show(total === 1 ? qsTr("Added to %1").arg(where) : qsTr("Added %1 posts to %2").arg(total).arg(where));
            else
                Toasts.show(qsTr("Could not add %1 of %2 posts").arg(total - ok).arg(total), { tone: "info" });
        });
    }

    function saveSearch(query) {
        SavedSearchesController.createSaved({ query: query, type: "search", name: viewTitle(query) },
                                       function (r) {
            if (r.ok) {
                Library.refreshSavedSearches();
                Toasts.show(qsTr("Search saved"));
            } else {
                Toasts.show(r.code === "CONFLICT" ? qsTr("Already saved")
                                                  : qsTr("Could not save the search"),
                            { tone: "info" });
            }
        });
    }

    function moveAlbum(id, delta) {
        const pinned = Library.albumSidebar.pinned || [];
        const at = pinned.indexOf(id);
        const to = Math.max(0, Math.min(pinned.length - 1, at + delta));
        if (at < 0 || to === at) return;
        Library.pinAlbum(id, true, to);
    }

    ContextMenu { id: menu }

    // ---------- layout ----------
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.sidebarInset
        anchors.rightMargin: 11
        anchors.bottomMargin: 12
        spacing: 0

        // Brand on the left; the held workspace as a chip on the right. Clicking the chip closes the
        // workspace and returns to the picker. A safe workspace carries a shield in the chip.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            Row {
                id: brand
                anchors.left: parent.left
                // Logo and the nav icons below share one column; labels share the next.
                anchors.leftMargin: Theme.navIconX + (Theme.navIconSlot - 24) / 2
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.navTextX - anchors.leftMargin - 24
                Rectangle {
                    width: 24; height: 24; radius: 7
                    color: "transparent"; border.width: 1; border.color: "#575c69"
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: "Panbooru"
                    color: Theme.text
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                    font.letterSpacing: -0.5
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Rectangle {
                id: workspaceChip
                visible: Workspace.currentName !== ""
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                // Room left of the brand; the name elides to fit it.
                readonly property real room: parent.width - brand.anchors.leftMargin - brand.width - 10
                width: chipRow.implicitWidth
                height: 28
                radius: 8
                color: chipHover.hovered ? "#22252d" : "#1b1d24"
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Close workspace “%1”").arg(Workspace.currentName)
                Accessible.description: Workspace.safeMode ? qsTr("Safe workspace") : ""
                Accessible.onPressAction: Workspace.switchWorkspace()
                Keys.onReturnPressed: Workspace.switchWorkspace()
                Keys.onSpacePressed: Workspace.switchWorkspace()

                Row {
                    id: chipRow
                    anchors.verticalCenter: parent.verticalCenter
                    leftPadding: 9
                    rightPadding: 7
                    spacing: 6
                    Icon {
                        visible: Workspace.safeMode
                        name: "rating"
                        size: 13
                        color: Theme.green
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Text {
                        id: chipName
                        width: Math.max(0, Math.min(implicitWidth, workspaceChip.room - chipRow.leftPadding
                                        - chipRow.rightPadding - chipRow.spacing - 14
                                        - (Workspace.safeMode ? 13 + chipRow.spacing : 0)))
                        text: Workspace.currentName
                        color: Theme.textMuted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Icon {
                        name: "log-out"
                        size: 14
                        color: chipHover.hovered ? Theme.text : Theme.textMuted
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
                FocusRing { shown: workspaceChip.activeFocus; baseRadius: 8 }
                HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: Workspace.switchWorkspace() }
                PbToolTip {
                    visible: chipHover.hovered
                    text: Workspace.safeMode ? qsTr("Close safe workspace") : qsTr("Close workspace")
                }
            }
        }

        // New search
        Rectangle {
            id: newSearch
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            Layout.bottomMargin: 16
            radius: 9
            color: newHover.hovered ? "#22252d" : "#1b1d24"
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.onPressAction: Shell.newSearch()
            Accessible.name: qsTr("New search")
            Keys.onReturnPressed: Shell.newSearch()
            Keys.onSpacePressed: Shell.newSearch()
            Row {
                anchors.left: parent.left
                anchors.leftMargin: Theme.navIconX + (Theme.navIconSlot - 18) / 2
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.navTextX - anchors.leftMargin - 18
                Icon { name: "plus"; size: 18; color: "#a5a9b4"; anchors.verticalCenter: parent.verticalCenter }
                Text { text: qsTr("New search"); color: "#a5a9b4"; font.pixelSize: Theme.fontSize
                       anchors.verticalCenter: parent.verticalCenter }
            }
            FocusRing { shown: newSearch.activeFocus; baseRadius: 9 }
            HoverHandler { id: newHover; cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: Shell.newSearch() }
        }

        // Exploration views
        ListView {
            id: viewList
            WheelScroller { flickable: viewList }
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 85
            clip: true
            model: Workspace.views
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }
            delegate: NavRow {
                id: viewRow
                required property int index
                required property var model
                required property string id
                required property string query
                required property bool progressKnown
                required property int progressPercent
                width: ListView.view.width - 4
                Component.onCompleted: root.requestCategory(query)
                onQueryChanged: root.requestCategory(query)
                label: root.viewTitle(query)
                iconName: root.viewIcon(query)
                iconColor: root.viewIconColor(query, active)
                active: model.active && Router.page === "explore"
                closable: true
                // Review progress only shows while an album is armed for the view.
                readonly property bool tracking: (Selection.quickRevision, Selection.quickTarget(viewRow.id).id !== undefined
                                                  && Selection.quickTarget(viewRow.id).id !== "")
                progress: tracking && progressKnown ? progressPercent : -1
                onActivated: Shell.activateView(viewRow.id)
                onCloseRequested: Shell.closeView(viewRow.id)
                onMiddleClicked: Shell.closeView(viewRow.id)
                onContextRequested: (x, y) => menu.show(viewRow, x, y, [
                    { id: "save", label: qsTr("Save search"), icon: "saved", disabled: !viewRow.query.trim() },
                    { id: "branch", label: qsTr("Duplicate in new view"), icon: "plus" },
                    { id: "close", label: qsTr("Close view"), icon: "x", shortcut: Shortcuts.label("close"), separator: true }
                ], function (action) {
                    if (action === "save") root.saveSearch(viewRow.query);
                    else if (action === "branch") Workspace.newView(viewRow.query, true);
                    else if (action === "close") Shell.closeView(viewRow.id);
                })
            }
            onCountChanged: if (Workspace.activeId) positionViewAtIndex(0, ListView.Contain)
        }

        // Divider between views and albums (drag or arrow keys)
        Item {
            id: divider
            Layout.fillWidth: true
            Layout.preferredHeight: 12
            Layout.topMargin: 8
            Layout.bottomMargin: 11
            activeFocusOnTab: true
            Accessible.role: Accessible.Slider
            Accessible.name: qsTr("Resize album section")
            Keys.onUpPressed: Prefs.albumHeight = Math.min(root.albumCeiling, Prefs.albumHeight + 16)
            Keys.onDownPressed: Prefs.albumHeight = Math.max(70, Prefs.albumHeight - 16)
            Rectangle {
                anchors.left: parent.left; anchors.right: parent.right; anchors.leftMargin: 5; anchors.rightMargin: 5
                anchors.top: parent.top
                height: 1; color: "#282b33"
            }
            Rectangle {
                anchors.fill: parent
                color: dividerArea.containsMouse || dividerArea.pressed ? "#2b8e9eb5" : "transparent"
            }
            FocusRing { shown: divider.activeFocus; baseRadius: 3 }
            MouseArea {
                id: dividerArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SizeVerCursor
                property real startY: 0
                property real startHeight: 0
                onPressed: mouse => {
                    startY = mapToItem(root, mouse.x, mouse.y).y;
                    startHeight = Prefs.albumHeight;
                }
                onPositionChanged: mouse => {
                    if (!pressed) return;
                    const y = mapToItem(root, mouse.x, mouse.y).y;
                    Prefs.albumHeight = Math.round(Math.max(70, Math.min(root.albumCeiling, startHeight + startY - y)));
                }
            }
        }

        Text {
            Layout.leftMargin: Theme.navIconX
            Layout.bottomMargin: 11
            text: qsTr("ALBUMS")
            color: "#6e7482"
            font.pixelSize: 9
            font.weight: Font.DemiBold
            font.letterSpacing: 1.6
        }

        // Temporary and pinned albums
        ListView {
            id: albumList
            WheelScroller { flickable: albumList }
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(Prefs.albumHeight, root.albumCeiling)
            Layout.bottomMargin: 12
            clip: true
            model: Library.sidebarAlbums
            boundsBehavior: Flickable.StopAtBounds
            spacing: 4
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }
            delegate: AlbumBanner {
                id: albumRow
                required property var modelData
                readonly property bool pinned: modelData.kind === "pinned"
                width: ListView.view.width - 4
                label: modelData.name
                coverSource: root.coverSrc(modelData)
                coverBlurred: CollectionData.faceBlurred(root.coverFace(modelData))
                kind: modelData.kind
                active: Router.page === "album" && Router.params.id === modelData.id
                dropTarget: root.dropTarget === modelData.id
                closable: !pinned
                closeLabel: qsTr("Close album")
                onActivated: Shell.activateAlbum(modelData.id)
                onCloseRequested: Shell.closeTemporary(modelData.id)
                onMiddleClicked: {
                    if (!pinned) Shell.closeTemporary(modelData.id);
                    else if (active) Shell.returnToPrevious();
                }
                onContextRequested: (x, y) => {
                    const pins = Library.albumSidebar.pinned || [];
                    const at = pins.indexOf(modelData.id);
                    const items = [
                        { id: "open", label: qsTr("Open"), icon: "external" },
                        { id: pinned ? "unpin" : "pin", label: pinned ? qsTr("Unpin") : qsTr("Pin"), icon: "pin" }
                    ];
                    if (pinned) {
                        items.push({ id: "up", label: qsTr("Move up"), icon: "up", disabled: at <= 0 });
                        items.push({ id: "down", label: qsTr("Move down"), icon: "up", disabled: at >= pins.length - 1 });
                    } else {
                        items.push({ id: "close", label: qsTr("Close"), icon: "x", separator: true });
                    }
                    // Not offered inside a safe workspace (docs/SAFE-MODE-PLAN.md §6).
                    if (!Workspace.safeMode)
                        items.push({ id: "safe", label: qsTr("Show in safe mode"), icon: "rating",
                                     checked: modelData.showInSafeMode === true, separator: true });
                    menu.show(albumRow, x, y, items, function (action) {
                        const id = modelData.id;
                        if (action === "open") Shell.activateAlbum(id);
                        else if (action === "pin") Library.pinAlbum(id, true, 0);
                        else if (action === "unpin") Library.pinAlbum(id, false);
                        else if (action === "up") root.moveAlbum(id, -1);
                        else if (action === "down") root.moveAlbum(id, 1);
                        else if (action === "close") Shell.closeTemporary(id);
                        else if (action === "safe" && !Workspace.safeMode)
                            AlbumsController.setShowInSafeMode(id, modelData.showInSafeMode !== true);
                    });
                }
                DropArea {
                    anchors.fill: parent
                    keys: [root.dropMime]
                    onEntered: drag => { root.dropTarget = albumRow.modelData.id; drag.accepted = true; }
                    onExited: if (root.dropTarget === albumRow.modelData.id) root.dropTarget = ""
                    onDropped: drop => { root.dropTarget = ""; root.dropped(drop, albumRow.modelData.id); }
                }
            }
        }

        // Fixed destinations
        Rectangle { Layout.fillWidth: true; height: 1; color: "#262932" }
        Item { Layout.preferredHeight: 10 }
        Repeater {
            model: root.destinations
            delegate: NavRow {
                id: destRow
                required property var modelData
                Layout.fillWidth: true
                width: parent ? parent.width : 200
                label: modelData.label
                iconName: modelData.icon
                active: Router.page === modelData.page
                dropTarget: modelData.page === "favorites" && root.dropTarget === "favorites"
                onActivated: Shell.go(modelData.page)
                onMiddleClicked: if (modelData.page === "favorites" && active) Shell.returnToPrevious()
                DropArea {
                    anchors.fill: parent
                    enabled: destRow.modelData.page === "favorites"
                    keys: [root.dropMime]
                    onEntered: drag => { root.dropTarget = "favorites"; drag.accepted = true; }
                    onExited: if (root.dropTarget === "favorites") root.dropTarget = ""
                    onDropped: drop => { root.dropTarget = ""; root.dropped(drop, "favorites"); }
                }
            }
        }

        TaskStrip {
            Layout.fillWidth: true
            visible: Library.taskVisible
        }
    }

    // Width resize handle on the right edge (not in the compact drawer, which has a fixed width)
    Item {
        id: sideHandle
        visible: !Shell.compact
        x: parent.width - 3
        width: 6
        height: parent.height
        z: 10
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Resize sidebar")
        Keys.onLeftPressed: Prefs.sidebarWidth = Prefs.sidebarWidth - 16
        Keys.onRightPressed: Prefs.sidebarWidth = Prefs.sidebarWidth + 16
        Rectangle {
            anchors.fill: parent
            color: sideArea.containsMouse || sideArea.pressed ? "#2b8e9eb5" : "transparent"
        }
        FocusRing { shown: sideHandle.activeFocus; baseRadius: 3 }
        MouseArea {
            id: sideArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            onPositionChanged: mouse => {
                if (!pressed) return;
                Prefs.sidebarWidth = Math.round(mapToItem(root, mouse.x, 0).x + 3);
            }
        }
    }
}
