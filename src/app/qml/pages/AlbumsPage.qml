import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Albums grid (UI Decisions section 9): fan covers, name filter, sort, create, pin, rename,
// cover editing, delete, multi-select. Data: page data of /albums (albums + albumPosts for the
// cover editor), reloaded after every change.
Item {
    id: page
    property var params: ({})

    property var albums: []
    property var albumPosts: ({})
    property bool loaded: false
    property string errorText: ""
    property string filter: ""
    property string sortMode: "Recently updated"
    property var selection: ({})
    property string anchorId: ""
    property string renameId: ""
    property string pendingDeleteId: ""
    property string editingId: ""
    property string deleteError: ""

    readonly property int selectedCount: Object.keys(selection).length
    readonly property bool selecting: selectedCount > 0

    readonly property var visibleAlbums: {
        const needle = filter.trim().toLowerCase();
        const items = albums.filter(a => a.name.toLowerCase().indexOf(needle) >= 0);
        const byId = (l, r) => l.id < r.id ? -1 : l.id > r.id ? 1 : 0;
        if (sortMode === "Name")
            items.sort((l, r) => l.name.localeCompare(r.name) || byId(l, r));
        else if (sortMode === "Creation date")
            items.sort((l, r) => (r.createdAt - l.createdAt) || byId(l, r));
        else
            items.sort((l, r) => (r.updatedAt - l.updatedAt) || byId(l, r));
        return items;
    }

    /// Opens the name field on the card. The page may have changed under the menu: the card is
    /// brought into view, and one that is gone is not renamed (nothing would end that).
    function startRename(id) {
        const index = visibleAlbums.findIndex(item => item.id === id);
        if (index < 0) return;
        grid.positionViewAtIndex(index, GridView.Contain);
        grid.forceLayout();
        renameId = id;
    }
    /// A change came in while a name was being typed: loaded once that ends.
    property bool reloadHeld: false
    onRenameIdChanged: {
        if (renameId === "" && reloadHeld) {
            reloadHeld = false;
            load();
        }
    }
    function load() {
        AlbumsController.loadPage(function (r) {
            if (!page) return; // left before the reply came
            if (page.renameId !== "") { // new cards would end the rename
                page.reloadHeld = true;
                return;
            }
            if (!r.ok) {
                page.errorText = r.message || qsTr("Albums could not be loaded");
                page.loaded = true;
                return;
            }
            page.errorText = "";
            const p = r.data || {};
            const y = grid.contentY; // a new model starts at the top
            page.albums = p.albums || [];
            grid.forceLayout();
            grid.contentY = Math.max(0, Math.min(y, grid.contentHeight - grid.height));
            page.albumPosts = p.albumPosts || {};
            page.loaded = true;
            page.devSection();
            // Drop selections of albums that no longer exist.
            const next = {};
            for (const a of page.albums)
                if (page.selection[a.id]) next[a.id] = true;
            page.selection = next;
        });
    }

    // Dev only (PANBOORU_START_PAGE=albums#cover|create|delete|menu): open a dialog for screenshots.
    property bool devDone: false
    function devSection() {
        if (devDone || !params || !params.section) return;
        devDone = true;
        const withItems = albums.find(a => a.itemCount > 0) || albums[0];
        if (params.section === "cover" && withItems) editCover(withItems.id);
        else if (params.section === "create") createDialog.ask(qsTr("Create album"), "");
        else if (params.section === "delete" && withItems) { pendingDeleteId = withItems.id; confirmDelete.open(); }
        else if (params.section === "select" && withItems) selection = ({ [withItems.id]: true });
    }

    // Album changes reload the page through AlbumsController.contentChanged (Backend::changed).
    function changed() {}

    function albumById(id) { return albums.find(a => a.id === id) || null; }

    function countLabel(n) { return n === 0 ? qsTr("Empty") : n === 1 ? qsTr("1 item") : qsTr("%1 items").arg(n); }

    // ---- selection ----
    function setSelection(ids) {
        const next = {};
        for (const id of ids) next[id] = true;
        selection = next;
    }
    function clickCard(id, modifiers) {
        const mod = modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier);
        if (mod === 0 && !selecting) {
            open(id);
            return;
        }
        const ids = visibleAlbums.map(a => a.id);
        if ((mod & Qt.ShiftModifier) && anchorId && ids.indexOf(anchorId) >= 0) {
            const a = ids.indexOf(anchorId), b = ids.indexOf(id);
            const next = Object.assign({}, selection);
            for (let i = Math.min(a, b); i <= Math.max(a, b); ++i) next[ids[i]] = true;
            selection = next;
        } else {
            const next = Object.assign({}, selection);
            if (next[id]) delete next[id]; else next[id] = true;
            selection = next;
            anchorId = id;
        }
    }
    function clearSelection() { selection = ({}); anchorId = ""; }

    onSelectingChanged: {
        if (selecting) Layers.push(page, function () { page.clearSelection(); });
        else Layers.remove(page);
    }
    Component.onDestruction: Layers.remove(page)

    // ---- actions ----
    function open(id) {
        Library.openAlbum(id, function (exists) {
            if (exists) Router.go("album", { id: id });
            else Toasts.show(qsTr("Album could not be opened"), { tone: "info" });
        });
    }

    function createAlbum(name) {
        AlbumsController.createAlbum(name, function (r) {
            if (!r.ok) {
                Toasts.show(r.message || qsTr("Album could not be created"), { tone: "info" });
                return;
            }
            page.changed();
        });
    }

    function renameAlbum(id, name) {
        AlbumsController.rename(id, name, function (r) {
            if (!r.ok)
                Toasts.show(r.message || qsTr("Album could not be renamed"), { tone: "info" });
            page.changed();
        });
    }

    function setPinned(id, pinned, cb) {
        AlbumsController.pin(id, pinned, -1, !pinned, function (r) {
            if (!r.ok)
                Toasts.show(r.message || qsTr("Album could not be updated"), { tone: "info" });
            if (cb) cb(r.ok);
        });
    }

    function pinSelection() {
        const chosen = albums.filter(a => selection[a.id]);
        const unpin = chosen.length > 0 && chosen.every(a => a.pinned);
        let left = chosen.length;
        for (const a of chosen)
            setPinned(a.id, !unpin, function () { if (--left === 0) { page.changed(); Library.refresh(); } });
    }

    function deleteAlbums(ids) {
        let left = ids.length, failed = "";
        if (left === 0) return;
        for (const id of ids) {
            AlbumsController.remove(id, function (r) {
                if (!r.ok) failed = r.message || qsTr("Album could not be deleted");
                if (--left === 0) {
                    if (failed) Toasts.show(failed, { tone: "info" });
                    // One removal is undoable at a time: offer it for a single album.
                    else if (ids.length === 1)
                        Library.refreshRemoval(function (removal) {
                            if (removal) Library.offerUndo(qsTr("Album deleted"), removal);
                        });
                    page.clearSelection();
                    page.changed();
                    Library.libraryChanged();
                }
            });
        }
    }

    function coverCandidates(id) {
        return (albumPosts[id] || []).map(p => ({
            itemId: p.id,
            src: p.availability === "ready" ? p.src : null,
            available: p.availability === "ready",
            blacklisted: p.blacklisted,
            tags: CollectionData.splitTags(p.tags)
        }));
    }

    function editorSlots(album) {
        const cands = coverCandidates(album.id);
        return CollectionData.fanSlots(album.cover).map(function (slot) {
            if (!slot) return null;
            const hit = cands.find(c => c.itemId === slot.itemId);
            return hit || Object.assign({ tags: [] }, slot);
        });
    }

    function editCover(id) {
        const album = albumById(id);
        if (!album) return;
        editingId = id;
        coverEditor.openWith(editorSlots(album), coverCandidates(id));
    }

    // Marking is only possible outside a safe workspace (the backend refuses it there).
    function setShownInSafeMode(id, show) {
        AlbumsController.setShowInSafeMode(id, show, function (r) {
            if (!r.ok)
                Toasts.show(r.message || qsTr("Album could not be updated"), { tone: "info" });
        });
    }

    function showMenu(card, x, y, album) {
        const items = [
            { id: "open", label: qsTr("Open"), icon: "book-image" },
            { id: "rename", label: qsTr("Rename"), icon: "pencil" },
            { id: "cover", label: qsTr("Edit cover"), icon: "image" },
            { id: "pin", label: album.pinned ? qsTr("Unpin") : qsTr("Pin"), icon: "pin" }
        ];
        if (Shell.compact)   // a finger has no modifier click
            items.splice(1, 0, { id: "select", label: qsTr("Select"), icon: "check" });
        if (!Workspace.safeMode)
            items.push({ id: "safe", label: qsTr("Show in safe mode"), icon: "shield",
                         checked: !!album.showInSafeMode });
        items.push({ id: "delete", label: qsTr("Delete"), icon: "trash", danger: true, separator: true });
        menu.show(card, x, y, items, function (action) {
            if (action === "open") page.open(album.id);
            else if (action === "select") page.clickCard(album.id, Qt.ControlModifier);
            else if (action === "safe") page.setShownInSafeMode(album.id, !album.showInSafeMode);
            else if (action === "rename") page.startRename(album.id);
            else if (action === "cover") page.editCover(album.id);
            else if (action === "pin") page.setPinned(album.id, !album.pinned, function () { page.changed(); Library.refresh(); });
            else if (action === "delete") { page.deleteError = ""; page.pendingDeleteId = album.id; confirmDelete.open(); }
        });
    }

    Component.onCompleted: load()
    Connections {
        target: Library
        function onLibraryChanged() { page.load(); }
    }
    Connections {
        target: AlbumsController
        function onContentChanged() { page.load(); }
    }

    ContextMenu { id: menu }

    Shortcut {
        sequence: StandardKey.SelectAll
        enabled: page.visible && !searchField.activeFocus
        onActivated: page.setSelection(page.visibleAlbums.map(a => a.id))
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: Shell.pageMargin
        anchors.rightMargin: anchors.leftMargin
        anchors.topMargin: Shell.compact ? 8 : 15   // the title is centred on the navigation pill
        spacing: 14

        RowLayout {
            Layout.preferredHeight: Math.max(34, Theme.touchTarget)
            Layout.leftMargin: Shell.titleInset
            spacing: 8
            MenuButton {}
            Text {
                objectName: "pageTitle"
                text: qsTr("Albums")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
                font.family: Theme.fontFamily
                Accessible.role: Accessible.Heading
            }
        }

        // Tools / selection bar
        Item {
            Layout.fillWidth: true
            implicitHeight: Math.max(38, Theme.touchTarget)
            visible: page.loaded && (page.albums.length > 0)

            RowLayout {
                anchors.fill: parent
                spacing: 8
                visible: !page.selecting

                PbTextField {
                    id: searchField
                    Layout.fillWidth: true
                    Layout.maximumWidth: 460
                    implicitHeight: Math.max(38, Theme.touchTarget)
                    placeholderText: qsTr("Search albums…")
                    leadingIcon: "search"
                    Accessible.name: qsTr("Album search")
                    onTextChanged: page.filter = text
                }
                IconButton {
                    id: sortButton
                    iconName: "sort"
                    label: qsTr("Sort albums")
                    onClicked: sortMenu.show(sortButton, 0, sortButton.height + 6,
                        CollectionData.albumSorts.map(m => ({ id: m, label: m, icon: m === page.sortMode ? "check" : "" })),
                        function (id) { page.sortMode = id; })
                }
                Item { visible: !Shell.compact; Layout.fillWidth: true }
                PbButton { visible: !Shell.compact; text: qsTr("Import download…"); variant: "quiet"; onClicked: importDownload.choose() }
                IconButton {
                    visible: Shell.compact
                    iconName: "plus"
                    label: qsTr("Create album")
                    onClicked: createDialog.ask(qsTr("Create album"), "")
                }
                IconButton {
                    id: moreButton
                    visible: Shell.compact
                    iconName: "ellipsis-vertical"
                    label: qsTr("More")
                    onClicked: moreMenu.show(moreButton, moreButton.width, moreButton.height,
                        [{ id: "import", label: qsTr("Import download…") }], () => importDownload.choose())
                }
                PbButton { visible: !Shell.compact; text: qsTr("Create album"); iconName: "plus"; onClicked: createDialog.ask(qsTr("Create album"), "") }
            }

            RowLayout {
                anchors.fill: parent
                spacing: 10
                visible: page.selecting
                IconButton { iconName: "x"; label: qsTr("Exit selection"); onClicked: page.clearSelection() }
                Text {
                    textFormat: Text.PlainText
                    text: qsTr("%1 selected").arg(page.selectedCount)
                    color: Theme.text
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                PbButton { visible: !Shell.compact; text: qsTr("Deselect all"); variant: "quiet"; onClicked: page.clearSelection() }
                Item { Layout.fillWidth: true }
                IconButton { iconName: "pin"; label: qsTr("Pin or unpin"); onClicked: page.pinSelection() }
                IconButton {
                    iconName: "trash"; label: qsTr("Delete albums"); tone: "danger"
                    onClicked: { page.deleteError = ""; page.pendingDeleteId = "*"; confirmDelete.open(); }
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            visible: page.errorText.length > 0
            text: page.errorText
            color: Theme.danger
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }

        GridView {
            id: grid
            WheelScroller { flickable: grid }
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.albums.length > 0 && page.visibleAlbums.length > 0
            clip: true
            model: page.visibleAlbums
            readonly property int columns: Shell.compact ? Math.max(2, Math.floor(width / 168))
                                                         : Math.max(1, Math.floor(width / 190))
            cellWidth: Math.floor(width / columns)
            cellHeight: 286
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { }

            delegate: Item {
                id: cell
                required property var modelData
                width: grid.cellWidth
                height: grid.cellHeight
                CollectionCard {
                    anchors.fill: parent
                    anchors.margins: 5
                    anchors.bottomMargin: 15
                    title: cell.modelData.name
                    subtitle: page.countLabel(cell.modelData.itemCount)
                    pinned: cell.modelData.pinned
                    shownInSafeMode: !!cell.modelData.showInSafeMode
                    slots: CollectionData.fanSlots(cell.modelData.cover)
                    selected: !!page.selection[cell.modelData.id]
                    renaming: page.renameId === cell.modelData.id
                    onRenamingChanged: if (renaming) beginRename()
                    onActivated: modifiers => page.clickCard(cell.modelData.id, modifiers)
                    onMenuRequested: (x, y) => page.showMenu(this, x, y, cell.modelData)
                    onCoverRequested: page.editCover(cell.modelData.id)
                    onDeleteRequested: { page.deleteError = ""; page.pendingDeleteId = cell.modelData.id; confirmDelete.open(); }
                    onRenameSubmitted: text => { page.renameId = ""; page.renameAlbum(cell.modelData.id, text); }
                    onRenameCancelled: page.renameId = ""
                }
            }
        }

        EmptyState {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.loaded && page.errorText === "" && page.albums.length === 0
            iconName: "book-image"
            title: qsTr("No albums yet")
            PbButton { text: qsTr("Create album"); variant: "primary"; onClicked: createDialog.ask(qsTr("Create album"), "") }
        }
        EmptyState {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.albums.length > 0 && page.visibleAlbums.length === 0
            iconName: "book-image"
            title: qsTr("No results")
        }
    }

    ContextMenu { id: sortMenu }
    ContextMenu { id: moreMenu }

    TextPromptDialog {
        id: createDialog
        confirmText: qsTr("Create")
        emptyMessage: qsTr("Enter a title.")
        onSubmitted: text => page.createAlbum(text)
    }

    ConfirmDialog {
        id: confirmDelete
        readonly property var ids: page.pendingDeleteId === "*" ? Object.keys(page.selection)
                                  : page.pendingDeleteId ? [page.pendingDeleteId] : []
        title: ids.length > 1 ? qsTr("Delete %1 albums?").arg(ids.length) : qsTr("Delete this album?")
        message: ids.length > 1
                 ? qsTr("Posts that belong to no other album and are not favorites are removed from the library.")
                 : qsTr("You can undo this for a minute. After that, posts that belong to no other album and are not favorites are removed from the library.")
                 + (Workspace.safeMode ? " " + qsTr("Posts in it that aren't shown in safe mode are removed too.") : "")
        confirmText: qsTr("Delete")
        danger: true
        onAccepted: page.deleteAlbums(ids)
    }

    CoverEditor {
        id: coverEditor
        onSaveRequested: ids => {
            beginSave();
            AlbumsController.setCover(page.editingId, ids, function (r) {
                coverEditor.finish(r.ok ? "" : (r.message || qsTr("Cover could not be saved")));
                if (r.ok) page.changed();
            });
        }
    }

    ImportDownloadSheet { id: importDownload }
}
