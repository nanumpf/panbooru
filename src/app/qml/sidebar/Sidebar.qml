import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// The sidebar (UI Decisions sections 7, 8, 11, 12, 13): brand, New search, exploration views,
// resizable album section, task bar, and the fixed destinations as a dock of icons. Width and album height persist in Prefs.
Item {
    id: root

    readonly property string dropMime: "application/x-panbooru-posts"
    readonly property var destinations: [
        { page: "albums", label: qsTr("Albums"), short: qsTr("Albums"), icon: "book-image", shortcut: "Mod+2" },
        { page: "favorites", label: qsTr("Favorites"), short: qsTr("Favorites"), icon: "heart", shortcut: "Mod+3" },
        { page: "saved", label: qsTr("Saved searches"), short: qsTr("Saved"), icon: "saved", shortcut: "Mod+4" },
        { page: "settings", label: qsTr("Settings"), short: qsTr("Settings"), icon: "settings", shortcut: "Mod+," }
    ]
    property string dropTarget: ""
    property var categories: ({})   // "<booru>\n<tag>" -> category, from the view's own booru
    readonly property int fixedBelow: dock.height + dock.Layout.topMargin + (Library.taskVisible ? 50 : 0)
    // The album section is as tall as its albums, up to 8 rows or 40% of the sidebar, and never
    // so tall that the views get less than their minimum; past that it scrolls.
    readonly property int albumRowPitch: Math.max(33, Theme.touchTarget) + 2   // AlbumRow height plus the list's spacing
    readonly property real albumCap: Math.max(albumRowPitch - 2,
                                              Math.min(8 * albumRowPitch - 2, Math.floor(height * 0.4),
                                                       height - 250 - fixedBelow))

    // The lists reach this far into the right inset, so their scroll bars cover less of the rows,
    // which end in line with New search and the dock.
    readonly property int scrollOverhang: 3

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

    function categoryKey(booru, tag) {
        return (booru || "") + "\n" + tag;
    }

    function viewIconColor(query, booru, active) {
        const tag = firstTag(query);
        const cat = tag ? categories[categoryKey(booru, tag)] : "";
        const colors = { artist: Theme.red, character: Theme.green, copyright: Theme.pink,
                         metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99" };
        return cat && colors[cat] ? colors[cat] : (active ? "#f1f1f7" : "#a5a9b4");
    }

    function viewIcon(query, booru) {
        const cat = categories[categoryKey(booru, firstTag(query))];
        return cat === "artist" ? "artist" : cat === "character" ? "character" : "search";
    }

    property var pendingTags: []   // categoryKey()s

    function requestCategory(query, booru) {
        const tag = firstTag(query);
        const key = categoryKey(booru, tag);
        if (tag && !(key in categories) && pendingTags.indexOf(key) < 0) {
            pendingTags = pendingTags.concat([key]);
            lookupTimer.restart();
        }
    }

    Timer {
        id: lookupTimer
        interval: 150
        onTriggered: {
            const keys = root.pendingTags;
            root.pendingTags = [];
            // One lookup per booru: SourceController.tagCategories(names, cb, booru),
            // cb({ok, categories: {tagName: category}}).
            const byBooru = {};
            for (const key of keys) {
                const cut = key.indexOf("\n");
                const booru = key.slice(0, cut);
                (byBooru[booru] = byBooru[booru] || []).push(key.slice(cut + 1));
            }
            for (const booru in byBooru) {
                const names = byBooru[booru];
                SourceController.tagCategories(names, function (r) {
                    if (!root || !r.ok) // it went away, or failed: the next view or edit asks again
                        return;
                    const next = Object.assign({}, root.categories);
                    // A name without an answer is asked for again by the next view or edit.
                    for (const n of names.filter(n => r.unanswered.indexOf(n) < 0))
                        next[root.categoryKey(booru, n)] = r.categories[n] || "general";
                    root.categories = next;
                }, booru);
            }
        }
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

    function saveSearch(viewId) {
        const view = Workspace.viewById(viewId);
        if (!view || !view.id) return;
        const body = SavedSearchesController.viewBody(view);
        body.type = "search";
        body.name = viewTitle(view.query);
        SavedSearchesController.createSaved(body, function (r) {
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

    // A new view in the background with the same search: query, filters, order, posted days, booru,
    // Multi-Booru state and blacklist switch; its id.
    function duplicateView(viewId) {
        const view = Workspace.viewById(viewId);
        if (!view || !view.id) return "";
        const id = Workspace.newView(view.query, true, view.booru);
        if (id && view.multi) {
            Workspace.setViewLeftOut(id, view.leftOut || []);
            Workspace.setViewMulti(id, true);
        }
        if (id)
            Workspace.copySearch(viewId, id);
        return id;
    }

    // Every post of the view into a folder (the download sheet); no sample posts here.
    function downloadAll(viewId) {
        const view = Workspace.viewById(viewId);
        if (!view || !String(view.query || "").trim()) return;
        downloadSheet.openWith(searchDownloads.viewRequest(view), String(view.query).trim(), []);
    }

    function moveAlbum(id, delta) {
        const pinned = Library.albumSidebar.pinned || [];
        const at = pinned.indexOf(id);
        const to = Math.max(0, Math.min(pinned.length - 1, at + delta));
        if (at < 0 || to === at) return;
        Library.pinAlbum(id, true, to);
    }

    // Opening an album unfolds the album section and brings the album's row into sight. A newly
    // opened temporary album may join Library.sidebarAlbums just after the navigation, so the
    // reveal waits for it until the next navigation. Folding the section while the album is open
    // keeps it folded.
    property string revealAlbumId: ""
    property int revealIndex: -1

    // 0 folded .. 1 unfolded. Folding and unfolding the album section slide its height (the one
    // animation in the sidebar, asked for explicitly); everything else about its size is instant.
    property real albumFold: Prefs.albumsFolded ? 0 : 1
    Behavior on albumFold { NumberAnimation { duration: 260; easing.type: Easing.OutQuint } }
    onAlbumFoldChanged: {
        if (albumFold === 1 && revealIndex >= 0) {
            albumList.positionViewAtIndex(revealIndex, ListView.Contain);
            revealIndex = -1;
        }
    }
    function revealAlbum() {
        if (!revealAlbumId) return;
        const albums = Library.sidebarAlbums || [];
        const at = albums.findIndex(a => a.id === revealAlbumId);
        if (at < 0) return;
        revealAlbumId = "";
        if (albumFold < 1) {
            revealIndex = at;                // after the section has unfolded
            Prefs.albumsFolded = false;
        } else {
            Qt.callLater(() => albumList.positionViewAtIndex(at, ListView.Contain));
        }
    }
    Connections {
        target: Router
        function onNavigated(page, params) {
            root.revealAlbumId = page === "album" && params && params.id ? String(params.id) : "";
            root.revealAlbum();
        }
    }
    Connections {
        target: Library
        function onSidebarAlbumsChanged() { root.revealAlbum(); }
    }

    // The dock names its buttons when all of them fit with their labels: each button then is at
    // least as wide as its own icon and label (4 px on each side, 5 between; in the phone layout the
    // label is under the icon), so a short label
    // takes less room than a long one. Otherwise all of them show icons only, in equal cells.
    FontMetrics { id: dockFont; font.pixelSize: Shell.compact ? 12 : 11; font.family: Theme.fontFamily }
    function dockNeed(label) { return (Shell.compact ? 4 : 4 + 15 + 5) + Math.ceil(dockFont.advanceWidth(label)) + 4; }
    readonly property bool dockLabels: {
        let total = dockRow.spacing * (destinations.length - 1);
        for (const d of destinations)
            total += dockNeed(d.short);
        return dockRow.width >= total;
    }

    ContextMenu { id: menu }
    SearchDownloadsController { id: searchDownloads }
    DownloadSheet { id: downloadSheet }

    // ---------- layout ----------
    // Sections sit 12 px apart, measured between what is visible: the logo, New search, row
    // highlights (1 px inside their rows), the Albums label (about 4 px inside its header), the
    // task bar and the dock. The margins below make up the difference. The left, right (inside the
    // 1 px border) and bottom edges all keep sidebarInset.
    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.sidebarInset
        anchors.rightMargin: Theme.sidebarInset + 1
        anchors.bottomMargin: Theme.sidebarInset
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
                Item {
                    width: 24; height: 24
                    anchors.verticalCenter: parent.verticalCenter
                    // The artwork has a 4% margin around its tile; 26 px makes the tile itself 24.
                    Image {
                        anchors.centerIn: parent
                        width: 26; height: 26
                        source: "qrc:/panbooru.svg"
                        sourceSize: Qt.size(Math.ceil(width * Screen.devicePixelRatio),
                                            Math.ceil(height * Screen.devicePixelRatio))
                    }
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

            WorkspaceChip {
                id: workspaceChip
                objectName: "workspaceChip"
                visible: Workspace.currentName !== ""
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                // Room left of the brand; the name elides to fit it.
                room: parent.width - brand.anchors.leftMargin - brand.width - 10
                name: Workspace.currentName
                safe: Workspace.safeMode
                onActivated: Workspace.switchWorkspace()
            }
        }

        // New search
        NewSearchButton {
            objectName: "newSearch"
            Layout.fillWidth: true
            Layout.preferredHeight: height
            Layout.bottomMargin: 6
            onActivated: Shell.newSearch()
        }

        // Exploration views
        ListView {
            id: viewList
            objectName: "viewList"
            WheelScroller { flickable: viewList }
            Layout.fillWidth: true
            Layout.rightMargin: -root.scrollOverhang
            Layout.fillHeight: true
            Layout.minimumHeight: 85
            clip: true
            // Part of the gap below New search is inside the list, so a scrolled list ends at its
            // separator line, not somewhere in the gap.
            topMargin: 5
            model: Workspace.views
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }
            // Rows make way for a dragged row (and close up after a closed one) with a short slide.
            // `move` too: when two neighbours swap, the model may report the other row as the
            // one that moved (the dragged row stays under the pointer either way).
            displaced: Transition { NumberAnimation { property: "y"; duration: 140; easing.type: Easing.OutQuad } }
            move: Transition { NumberAnimation { property: "y"; duration: 140; easing.type: Easing.OutQuad } }

            // The row being dragged and the pointer in list coordinates. Near or past an edge the
            // list keeps scrolling, every frame, faster the further out the pointer is.
            property Item dragRow: null
            property real dragPointerY: 0
            readonly property real edgeZone: 28
            readonly property real edgeDepth: !dragRow ? 0
                : dragPointerY < edgeZone ? dragPointerY - edgeZone
                : dragPointerY > height - edgeZone ? dragPointerY - (height - edgeZone) : 0
            function followDrag() {
                if (dragRow)
                    dragRow.follow(mapToItem(contentItem, 0, dragPointerY).y);
            }
            FrameAnimation {
                running: viewList.dragRow !== null && viewList.edgeDepth !== 0
                onTriggered: {
                    // Up to 900 px/s, reached 40 px past the edge zone's inner border.
                    const speed = Math.max(-1, Math.min(1, viewList.edgeDepth / (viewList.edgeZone + 40))) * 900;
                    const top = viewList.originY - viewList.topMargin;
                    const bottom = top + Math.max(0, viewList.contentHeight - viewList.height);
                    const next = Math.max(top, Math.min(bottom, viewList.contentY + speed * frameTime));
                    if (next !== viewList.contentY) {
                        viewList.contentY = next;
                        viewList.followDrag();
                    }
                }
            }
            delegate: NavRow {
                id: viewRow
                required property int index
                required property var model
                required property string id
                required property string query
                required property string booru
                required property bool progressKnown
                required property int progressPercent
                required property bool multi
                width: ListView.view.width - root.scrollOverhang
                // A Multi-Booru view's tags are looked up on the default booru.
                readonly property string tagBooru: multi ? BoorusController.defaultBooru : booru
                Component.onCompleted: root.requestCategory(query, tagBooru)
                onQueryChanged: root.requestCategory(query, tagBooru)
                onTagBooruChanged: root.requestCategory(query, tagBooru)
                label: root.viewTitle(query)
                iconName: root.viewIcon(query, tagBooru)
                iconColor: root.viewIconColor(query, tagBooru, active)
                active: model.active && Router.page === "explore"
                closable: true
                // Review progress only shows while an album is armed for the view.
                readonly property bool tracking: !!QuickAlbum.target(viewRow.id).id
                progress: tracking && progressKnown ? progressPercent : -1
                draggable: viewList.count > 1
                z: dragging || settle.running ? 1 : 0
                // While dragged, the row is drawn at `dragTop` (list content coordinates), under the
                // pointer, wherever its slot is; the other rows slide out of its way as it passes
                // their middle, and on release it slides into its slot.
                property real dragTop: 0
                transform: Translate { id: lift }
                onYChanged: if (dragging) lift.y = dragTop - y
                NumberAnimation { id: settle; target: lift; property: "y"; to: 0; duration: 140; easing.type: Easing.OutQuad }
                // Draws the row with its pick-up point at `pointerY` (list content coordinates) and
                // moves it to the slot its middle is over.
                // Rows start at originY, not 0: it drifts once rows are added, removed or moved
                // while the list is scrolled (also during this drag). The row stays inside the
                // visible part: a slot outside it would make the ListView destroy this delegate.
                function follow(pointerY) {
                    settle.stop();
                    const first = viewList.originY;
                    const lowest = Math.max(first, viewList.contentY);
                    const highest = Math.min(first + viewList.contentHeight, viewList.contentY + viewList.height) - height;
                    dragTop = Math.max(lowest, Math.min(highest, pointerY - pressY));
                    lift.y = dragTop - viewRow.y;
                    const to = Math.max(0, Math.min(viewList.count - 1, Math.floor((dragTop - first + height / 2) / height)));
                    if (to !== viewRow.index)
                        Workspace.moveView(viewRow.id, to);
                }
                onDragMoved: (x, y) => {
                    viewList.dragRow = viewRow;
                    viewList.dragPointerY = mapToItem(viewList, x, y).y;
                    viewList.followDrag();
                }
                onDragEnded: {
                    if (viewList.dragRow === viewRow)
                        viewList.dragRow = null;
                    settle.start();
                }
                Component.onDestruction: if (viewList.dragRow === viewRow) viewList.dragRow = null
                onActivated: Shell.activateView(viewRow.id)
                onCloseRequested: Shell.closeView(viewRow.id)
                onMiddleClicked: Shell.closeView(viewRow.id)
                onContextRequested: (x, y) => menu.show(viewRow, x, y, [
                    { id: "save", label: qsTr("Save search"), icon: "saved", disabled: !viewRow.query.trim() },
                    // Not for Multi-Booru: it would take one booru's posts only.
                    { id: "download", label: qsTr("Download all…"), icon: "download", disabled: !viewRow.query.trim() },
                    { id: "branch", label: qsTr("Duplicate in new view"), icon: "plus" },
                    { id: "close", label: qsTr("Close view"), icon: "x", shortcut: Shortcuts.label("close"), separator: true }
                ].filter(item => item.id !== "download" || !viewRow.multi), function (action) {
                    if (action === "save") root.saveSearch(viewRow.id);
                    else if (action === "download") root.downloadAll(viewRow.id);
                    else if (action === "branch") root.duplicateView(viewRow.id);
                    else if (action === "close") Shell.closeView(viewRow.id);
                })
            }
            // Bring a new view into sight; a closed one leaves the list where it is.
            Connections {
                target: Workspace.views
                function onRowsInserted(parent, first, last) {
                    viewList.positionViewAtIndex(first, ListView.Contain);
                }
            }
        }

        // The Albums header folds the album section (remembered in Prefs). While folded it shows
        // how many albums are hidden; the chevron shows on hover and while folded. The count sits
        // after the chevron, so showing or hiding it never moves the turning chevron.
        Item {
            id: albumHeader
            Layout.fillWidth: true
            Layout.preferredHeight: 22
            Layout.topMargin: 5   // its capitals as far under the views as from the left edge
            readonly property bool folded: Prefs.albumsFolded
            readonly property bool lit: headerHover.hovered || visualFocus
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.name: folded ? qsTr("Show albums") : qsTr("Hide albums")
            Accessible.onPressAction: toggle()
            Keys.onReturnPressed: toggle()
            Keys.onEnterPressed: toggle()
            Keys.onSpacePressed: toggle()
            function toggle() {
                // Unfolding fades the chevron out with the fold even under the pointer; it shows
                // on hover again once the pointer or focus has left and come back.
                if (Prefs.albumsFolded)
                    chevronHeld = true;
                Prefs.albumsFolded = !Prefs.albumsFolded;
            }
            property bool chevronHeld: false
            readonly property bool chevronLit: lit && !chevronHeld
            readonly property bool visualFocus: activeFocus && focusReason !== Qt.MouseFocusReason
            property int focusReason: Qt.OtherFocusReason
            onActiveFocusChanged: if (!activeFocus) { focusReason = Qt.OtherFocusReason; chevronHeld = false; }

            Row {
                x: Theme.navIconX
                anchors.verticalCenter: parent.verticalCenter
                spacing: 5
                Text {
                    objectName: "albumsLabel"
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Albums")
                    color: albumHeader.lit ? "#a5a9b4" : "#6e7482"
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                    font.weight: Font.DemiBold
                }
                Icon {
                    // Unhovered, it fades with the fold itself (out while unfolding, in while
                    // folding); hover shows it at once.
                    opacity: albumHeader.chevronLit ? 1 : 1 - root.albumFold
                    anchors.verticalCenter: parent.verticalCenter
                    name: "chevron-right"
                    size: 12
                    rotation: 90 * root.albumFold
                    color: albumHeader.lit ? "#a5a9b4" : "#6e7482"
                }
                Text {
                    textFormat: Text.PlainText
                    visible: albumHeader.folded && albumList.count > 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: albumList.count
                    color: "#5b6170"
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                    font.weight: Font.DemiBold
                }
            }
            FocusRing { shown: albumHeader.visualFocus; baseRadius: 4 }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onPressed: albumHeader.focusReason = Qt.MouseFocusReason
                onClicked: albumHeader.toggle()
            }
            HoverHandler {
                id: headerHover
                onHoveredChanged: if (!hovered) albumHeader.chevronHeld = false
            }
        }

        // Temporary and pinned albums, in a drawer that folds under the header. The drawer's
        // height is the one animated value, kept to whole pixels here: layouts snap sizes to the
        // pixel grid, and a fractional height left a last pixel that snapped away on the final
        // frame. The list inside keeps its full height and is only clipped.
        Item {
            id: albumDrawer
            Layout.fillWidth: true
            Layout.rightMargin: -root.scrollOverhang
            readonly property int fullHeight: albumList.count === 0 ? 0 : 5 + Math.ceil(albumList.fullHeight) + 1
            Layout.preferredHeight: Math.floor(fullHeight * root.albumFold)
            clip: true
            ListView {
                id: albumList
                objectName: "albumList"
                WheelScroller { flickable: albumList }
                width: parent.width
                y: 5
                height: fullHeight
                visible: root.albumFold > 0   // folded rows take no keyboard focus
                readonly property real fullHeight: count === 0 ? 0
                                                   : Math.min(count * root.albumRowPitch - 2, root.albumCap)
                clip: true
                model: KeyedListModel { id: albumModel; items: Library.sidebarAlbums }   // rows outlive a change of an album
                boundsBehavior: Flickable.StopAtBounds
                spacing: 2
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded; width: 6 }
                delegate: AlbumRow {
                    id: albumRow
                    required property var modelData
                    readonly property bool pinned: modelData.kind === "pinned"
                    width: ListView.view.width - root.scrollOverhang
                    label: modelData.name
                    readonly property var face: CollectionData.albumFace(modelData)
                    coverSource: CollectionData.faceSource(face)
                    coverBlurred: CollectionData.faceBlurred(face)
                    kind: modelData.kind
                    active: Router.page === "album" && Router.params.id === modelData.id
                    dropTarget: root.dropTarget === modelData.id
                    closable: !pinned
                    closeLabel: qsTr("Close album")
                    // The row and its cover's URL outlive the change, so a failed cover would stay.
                    Connections {
                        target: albumModel
                        function onItemsChanged() { albumRow.retryCover(); }
                    }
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
        }

        TaskStrip {
            Layout.fillWidth: true
            visible: Library.taskVisible
        }

        // Fixed destinations: a dock of equal-width icon buttons on a raised surface.
        Rectangle {
            id: dock
            objectName: "dock"
            Layout.fillWidth: true
            Layout.topMargin: 10
            Layout.preferredHeight: height
            height: dockRow.implicitHeight + 12
            radius: 10
            color: "#1b1d24"   // New search's surface
            RowLayout {
                id: dockRow
                anchors.fill: parent
                anchors.margins: 6
                spacing: 4
                Repeater {
                    model: root.destinations
                    delegate: DockButton {
                        id: destButton
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.preferredWidth: root.dockLabels ? root.dockNeed(modelData.short) : 1
                        Layout.minimumWidth: root.dockLabels ? root.dockNeed(modelData.short) : 0
                        Layout.preferredHeight: implicitHeight
                        label: modelData.label
                        iconName: modelData.icon
                        shortLabel: modelData.short
                        showLabel: root.dockLabels
                        shortcut: modelData.shortcut
                        active: Router.page === modelData.page
                        dropTarget: modelData.page === "favorites" && root.dropTarget === "favorites"
                        onActivated: Shell.go(modelData.page)
                        onMiddleClicked: if (modelData.page === "favorites" && active) Shell.returnToPrevious()
                        DropArea {
                            anchors.fill: parent
                            enabled: destButton.modelData.page === "favorites"
                            keys: [root.dropMime]
                            onEntered: drag => { root.dropTarget = "favorites"; drag.accepted = true; }
                            onExited: if (root.dropTarget === "favorites") root.dropTarget = ""
                            onDropped: drop => { root.dropTarget = ""; root.dropped(drop, "favorites"); }
                        }
                    }
                }
            }
        }
    }

    // A scrolled view list ends in a line across the sidebar on each side that has more rows.
    Rectangle {
        objectName: "viewsTopLine"
        y: viewList.y
        width: root.width - 1
        height: 1
        color: "#22242b"
        visible: !viewList.atYBeginning
    }
    Rectangle {
        objectName: "viewsBottomLine"
        y: viewList.y + viewList.height - 1
        width: root.width - 1
        height: 1
        color: "#22242b"
        visible: !viewList.atYEnd
    }

    // Width resize handle on the right edge (not in the compact drawer, which has a fixed width)
    Item {
        id: sideHandle
        visible: !Shell.compact
        // 12 px centred on the edge: half over the sidebar, half over the content.
        x: parent.width - width / 2
        width: 12
        height: parent.height
        z: 10
        activeFocusOnTab: true
        Accessible.role: Accessible.Slider
        Accessible.name: qsTr("Resize sidebar")
        Keys.onLeftPressed: Prefs.sidebarWidth = Prefs.sidebarWidth - 16
        Keys.onRightPressed: Prefs.sidebarWidth = Prefs.sidebarWidth + 16
        // No hover band: the resize cursor is the only cue.
        FocusRing { shown: sideHandle.activeFocus; baseRadius: 3 }
        MouseArea {
            id: sideArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            // The edge keeps its distance to the pointer from the press, so it does not jump to it.
            property real grabOffset: 0
            onPressed: mouse => grabOffset = root.width - mapToItem(root, mouse.x, 0).x
            onPositionChanged: mouse => {
                if (!pressed) return;
                Prefs.sidebarWidth = Math.round(mapToItem(root, mouse.x, 0).x + grabOffset);
            }
        }
    }
}
