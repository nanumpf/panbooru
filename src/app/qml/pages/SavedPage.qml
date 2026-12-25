import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Saved searches (UI Decisions section 10): grid of fan covers (stored with each search), keyword and type filter, open in Explore, rename, cover, type, create album,
// delete, multi-select delete.
Item {
    id: page
    property var params: ({})

    property var searches: []
    property var previews: ({})          // id -> [{itemId, src, available, tags, ...}] (loadPreview)
    property bool loaded: false
    property string errorText: ""
    property string filter: ""
    property string typeFilter: "All"
    property var selection: ({})
    property string anchorId: ""
    property string renameId: ""
    property string pendingDeleteId: ""
    property string editingId: ""
    property string typeId: ""
    property string albumSourceId: ""
    property string previewKey: ""
    property bool devDone: false

    readonly property int selectedCount: Object.keys(selection).length
    readonly property bool selecting: selectedCount > 0
    readonly property var typeFilters: ["All", "Artist", "Character", "Search"]

    readonly property var visibleSearches: searches.filter(function (s) {
        const needle = filter.trim().toLowerCase();
        return s.name.toLowerCase().indexOf(needle) >= 0
            && (typeFilter === "All" || typeLabel(s.type) === typeFilter);
    })

    function typeLabel(t) { return t === "artist" ? qsTr("Artist") : t === "character" ? qsTr("Character") : qsTr("Search"); }
    // Stable value for the filter (labels are translated).
    function typeKey(t) { return t === "artist" ? "Artist" : t === "character" ? "Character" : "Search"; }

    /// Opens the name field on the card. The page may have changed under the menu: the card is
    /// brought into view, and one that is gone is not renamed (nothing would end that).
    function startRename(id) {
        const index = visibleSearches.findIndex(item => item.id === id);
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
        SavedSearchesController.loadPage(function (r) {
            if (!page) return; // left before the reply came
            if (page.renameId !== "") { // new cards would end the rename
                page.reloadHeld = true;
                return;
            }
            if (!r.ok) {
                page.errorText = r.message || qsTr("Saved searches could not be loaded");
                page.loaded = true;
                return;
            }
            page.errorText = "";
            const y = grid.contentY; // a new model starts at the top
            page.searches = (r.data || {}).savedSearches || [];
            grid.forceLayout();
            grid.contentY = Math.max(0, Math.min(y, grid.contentHeight - grid.height));
            page.loaded = true;
            const next = {};
            for (const s of page.searches)
                if (page.selection[s.id]) next[s.id] = true;
            page.selection = next;
            page.loadPreviews();
            if (!page.devDone && page.params && page.params.section === "cover" && page.searches.length > 0) {
                page.devDone = true;
                Qt.callLater(() => page.editCover(page.searches[0].id));
            }
        });
    }

    // Saved-search changes reload the page through SavedSearchesController.contentChanged.
    function changed() {}

    function searchById(id) { return searches.find(s => s.id === id) || null; }

    // A cover is stored with its search when that is saved, and drawn from disk. One that is missing
    // (a search from before that, a booru that did not answer, a safe workspace) is sampled from
    // the first results of the saved query, and stored.
    function lacksCover(s) {
        const slots = (s.cover.slots || []).filter(slot => slot);
        return slots.length === 0 || slots.some(slot => !slot.src);
    }
    function loadPreviews() {
        const missing = searches.filter(s => lacksCover(s));
        const key = missing.map(s => s.id + ":" + s.booru + ":" + s.query + ":" + s.updatedAt).join("\n");
        if (key === previewKey)
            return;
        previewKey = key;
        for (const s of missing) {
            const id = s.id;
            if (!previews[id])
                SavedSearchesController.loadCover(s, picks => { if (page && page.setPreview) page.setPreview(id, picks); });
        }
    }
    function setPreview(id, picks) {
        const next = Object.assign({}, previews);
        next[id] = picks;
        previews = next;
    }
    // The first results of one search, for the cover editor and the download sheet's file names.
    function samplePosts(s, done) {
        if (s.postedFrom || s.postedTo) // resolved in Explore; no sample here
            return;
        SavedSearchesController.loadPreview(s, function (picks) {
            if (!page || !page.setPreview) return; // left before the reply came
            page.setPreview(s.id, picks);
            if (done) done(picks);
        });
    }

    // Previews can arrive while the cover editor is already open: feed them in.
    onPreviewsChanged: {
        if (!coverEditor.opened || !editingId) return;
        const s = searchById(editingId);
        if (!s) return;
        coverEditor.candidates = previews[editingId] || [];
        if (coverEditor.draft.every(d => d === null))
            coverEditor.draft = editorSlots(s);
    }

    // A stored cover holds post keys. A post that is not in the library shows the preview stored
    // with the cover; where that is missing, its sample while it is one of the first results. The
    // sample says nothing about the blacklist, the slot does.
    function slotsFor(s) {
        const remote = previews[s.id] || [];
        return CollectionData.fanSlots(s.cover, remote).map(function (slot) {
            const hit = slot && !slot.src ? remote.find(c => c.itemId === slot.itemId) : null;
            return hit ? Object.assign({}, hit, { blacklisted: slot.blacklisted === true }) : slot;
        });
    }

    function editorSlots(s) {
        const remote = previews[s.id] || [];
        return slotsFor(s).map(function (slot) {
            if (!slot) return null;
            const hit = remote.find(c => c.itemId === slot.itemId);
            return Object.assign({ tags: [] }, hit || slot, { blacklisted: slot.blacklisted === true });
        });
    }

    // ---- selection ----
    function clickCard(id, modifiers) {
        const mod = modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier);
        if (mod === 0 && !selecting) {
            openSearch(id);
            return;
        }
        const ids = visibleSearches.map(s => s.id);
        const next = Object.assign({}, selection);
        if ((mod & Qt.ShiftModifier) && anchorId && ids.indexOf(anchorId) >= 0) {
            const a = ids.indexOf(anchorId), b = ids.indexOf(id);
            for (let i = Math.min(a, b); i <= Math.max(a, b); ++i) next[ids[i]] = true;
        } else {
            if (next[id]) delete next[id]; else next[id] = true;
            anchorId = id;
        }
        selection = next;
    }
    function clearSelection() { selection = ({}); anchorId = ""; }
    onSelectingChanged: {
        if (selecting) Layers.push(page, function () { page.clearSelection(); });
        else Layers.remove(page);
    }
    Component.onDestruction: Layers.remove(page)

    // ---- actions ----
    function openSearch(id) {
        SavedSearchesController.open(id, function (r) {
            const ex = r.ok && r.data ? r.data.exploration : null;
            if (!ex) {
                Toasts.show(r.message || qsTr("Saved search could not be opened"), { tone: "info" });
                return;
            }
            Workspace.openSavedSearch(ex);
            Router.go("explore");
        });
    }

    function update(id, body, errText) {
        SavedSearchesController.update(id, body, function (r) {
            if (!r.ok) Toasts.show(r.message || errText, { tone: "info" });
            page.changed();
        });
    }

    function deleteSearches(ids) {
        let left = ids.length, failed = "";
        for (const id of ids) {
            SavedSearchesController.remove(id, function (r) {
                if (!r.ok) failed = r.message || qsTr("Saved search could not be deleted");
                if (--left === 0) {
                    if (failed) Toasts.show(failed, { tone: "info" });
                    page.clearSelection();
                    page.changed();
                }
            });
        }
    }

    function createAlbumFrom(sourceId, name) {
        const s = searchById(sourceId);
        if (!s) return;
        // A refused import leaves no album behind (AlbumsController.importIntoNewAlbum).
        const body = { operation: "add", destination: "album", source: "saved-search",
                       booru: s.booru, multi: s.multi === true,
                       query: s.query, rating: s.rating, media: s.media, sort: s.sort,
                       postedFrom: s.postedFrom, postedTo: s.postedTo,
                       timeZone: Intl.DateTimeFormat().resolvedOptions().timeZone || "UTC" };
        AlbumsController.importIntoNewAlbum(name, body, function (ir) {
            Library.refreshAlbums();
            Library.refreshJobs();
            if (!ir.ok)
                Toasts.show(ir.message || qsTr("Import could not be started"), { tone: "info" });
        });
    }

    // Every post of the saved search into a folder (the download sheet).
    function downloadSearch(id) {
        const s = searchById(id);
        if (!s) return;
        const body = { source: "saved-search", booru: s.booru, multi: s.multi === true,
                       query: s.query, rating: s.rating, media: s.media,
                       postedFrom: s.postedFrom, postedTo: s.postedTo,
                       timeZone: Intl.DateTimeFormat().resolvedOptions().timeZone || "UTC" };
        downloadSheet.openWith(body, s.name || s.query, page.previews[id] || []);
        samplePosts(s, function (picks) {
            if (downloadSheet.opened && downloadSheet.request === body)
                downloadSheet.setSamples(picks);
        });
    }

    function editCover(id) {
        const s = searchById(id);
        if (!s) return;
        editingId = id;
        coverEditor.openWith(editorSlots(s), previews[id] || []);
        samplePosts(s);
    }

    function showMenu(card, x, y, s) {
        menu.show(card, x, y, [
            { id: "open", label: qsTr("Open"), icon: "search" },
            { id: "select", label: qsTr("Select"), icon: "check" },
            { id: "rename", label: qsTr("Rename"), icon: "pencil" },
            { id: "cover", label: qsTr("Edit cover"), icon: "image" },
            { id: "type", label: qsTr("Change type"), icon: "sliders" },
            { id: "album", label: qsTr("Create album"), icon: "book-image" },
            { id: "download", label: qsTr("Download…"), icon: "download" },
            { id: "delete", label: qsTr("Delete"), icon: "trash", danger: true, separator: true }
            // A Multi-Booru search has no whole-search actions: they would run on one booru only.
        ].filter(item => (!s.multi || (item.id !== "album" && item.id !== "download"))
                         && (item.id !== "select" || Shell.compact)), function   // a finger has no modifier click
         (action) {
            if (action === "open") page.openSearch(s.id);
            else if (action === "select") page.clickCard(s.id, Qt.ControlModifier);
            else if (action === "rename") page.startRename(s.id);
            else if (action === "cover") page.editCover(s.id);
            else if (action === "type") { page.typeId = s.id; typeBox.currentIndex = ["search", "artist", "character"].indexOf(s.type); typeDialog.open(); }
            else if (action === "album") { page.albumSourceId = s.id; albumDialog.ask(qsTr("Create album"), ""); }
            else if (action === "download") page.downloadSearch(s.id);
            else if (action === "delete") { page.pendingDeleteId = s.id; confirmDelete.open(); }
        });
    }

    Component.onCompleted: load()
    Connections {
        target: Library
        function onLibraryChanged() { page.load(); }
    }
    Connections {
        target: SavedSearchesController
        function onContentChanged() { page.load(); }
    }

    ContextMenu { id: menu }
    DownloadSheet { id: downloadSheet }
    ContextMenu { id: filterMenu }

    Shortcut {
        sequence: StandardKey.SelectAll
        enabled: page.visible && !searchField.activeFocus
        onActivated: { const n = {}; page.visibleSearches.forEach(s => n[s.id] = true); page.selection = n; }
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
                text: qsTr("Saved searches")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
                font.family: Theme.fontFamily
                Accessible.role: Accessible.Heading
            }
        }

        Item {
            Layout.fillWidth: true
            implicitHeight: Math.max(38, Theme.touchTarget)
            visible: page.loaded && page.searches.length > 0

            RowLayout {
                anchors.fill: parent
                spacing: 8
                visible: !page.selecting
                PbTextField {
                    id: searchField
                    Layout.fillWidth: true
                    Layout.maximumWidth: 460
                    implicitHeight: Math.max(38, Theme.touchTarget)
                    placeholderText: qsTr("Search saved searches…")
                    leadingIcon: "search"
                    Accessible.name: qsTr("Saved search")
                    onTextChanged: page.filter = text
                }
                IconButton {
                    id: filterButton
                    iconName: "sliders"
                    label: qsTr("Filter saved search type")
                    active: page.typeFilter !== "All"
                    onClicked: filterMenu.show(filterButton, 0, filterButton.height + 6,
                        page.typeFilters.map(t => ({ id: t, label: t === "All" ? qsTr("All") : page.typeLabel(t.toLowerCase()), icon: t === page.typeFilter ? "check" : "" })),
                        function (id) { page.typeFilter = id; })
                }
                Item { visible: !Shell.compact; Layout.fillWidth: true }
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
                IconButton { iconName: "trash"; label: qsTr("Delete saved searches"); tone: "danger"
                    onClicked: { page.pendingDeleteId = "*"; confirmDelete.open(); } }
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
            visible: page.visibleSearches.length > 0
            clip: true
            model: page.visibleSearches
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
                    placeholderIcon: "saved"
                    title: cell.modelData.name
                    subtitle: page.typeLabel(cell.modelData.type)
                    slots: page.slotsFor(cell.modelData)
                    selected: !!page.selection[cell.modelData.id]
                    renaming: page.renameId === cell.modelData.id
                    onRenamingChanged: if (renaming) beginRename()
                    onActivated: modifiers => page.clickCard(cell.modelData.id, modifiers)
                    onMenuRequested: (x, y) => page.showMenu(this, x, y, cell.modelData)
                    onCoverRequested: page.editCover(cell.modelData.id)
                    onDeleteRequested: { page.pendingDeleteId = cell.modelData.id; confirmDelete.open(); }
                    onRenameSubmitted: text => { page.renameId = ""; page.update(cell.modelData.id, { name: text }, qsTr("Saved search could not be renamed")); }
                    onRenameCancelled: page.renameId = ""
                }
            }
        }

        EmptyState {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.loaded && page.errorText === "" && page.searches.length === 0
            iconName: "saved"
            title: qsTr("No saved searches yet")
            description: qsTr("Save an applied search using the bookmark button beside the search field.")
        }
        EmptyState {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.searches.length > 0 && page.visibleSearches.length === 0
            iconName: "saved"
            title: qsTr("No results")
        }
    }

    TextPromptDialog {
        id: albumDialog
        confirmText: qsTr("Create")
        emptyMessage: qsTr("Enter a title.")
        onSubmitted: text => page.createAlbumFrom(page.albumSourceId, text)
    }

    PbDialog {
        id: typeDialog
        title: qsTr("Change type")
        confirmText: qsTr("Save")
        initialFocus: typeBox
        onAccepted: page.update(page.typeId, { type: ["search", "artist", "character"][typeBox.currentIndex] },
                                qsTr("Saved search could not be updated"))
        PbComboBox {
            id: typeBox
            width: parent.width
            model: [qsTr("Search"), qsTr("Artist"), qsTr("Character")]
        }
    }

    ConfirmDialog {
        id: confirmDelete
        readonly property var ids: page.pendingDeleteId === "*" ? Object.keys(page.selection)
                                  : page.pendingDeleteId ? [page.pendingDeleteId] : []
        title: ids.length > 1 ? qsTr("Delete %1 saved searches?").arg(ids.length) : qsTr("Delete this saved search?")
        message: qsTr("Open exploration views are not affected.")
        confirmText: qsTr("Delete")
        danger: true
        onAccepted: page.deleteSearches(ids)
    }

    CoverEditor {
        id: coverEditor
        searchPlaceholder: qsTr("Find images by tag…")
        onSaveRequested: ids => {
            beginSave();
            SavedSearchesController.setCover(page.editingId, ids, page.previews[page.editingId] || [], function (r) {
                coverEditor.finish(r.ok ? "" : (r.message || qsTr("Cover could not be saved")));
                if (r.ok) page.changed();
            });
        }
    }
}
