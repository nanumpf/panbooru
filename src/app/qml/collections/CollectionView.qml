import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Shared body of the Album and Favorites pages: heading, local-library search (query, sort,
// tag suggestions), the Gallery over the library posts, selection actions (album, favorite,
// download, remove with undo) and the Viewer overlay.
//
//   CollectionView { kind: "album"; albumId: "..." }   or   CollectionView { kind: "favorites" }
//
// Data comes from page data (`/albums/<id>` -> {album, posts, query, sort, explanation},
// `/favorites` -> {favorites, ...}); see docs/api/collections.md.
FocusScope {
    id: view

    property string kind: "favorites"       // "album" | "favorites"
    property string albumId: ""

    property var album: null
    property var items: []                  // raw library posts from the server
    property var posts: []                  // gallery posts (queued downloads hidden)
    property string query: ""               // applied query
    property string sort: "Date added"      // applied sort
    property string explanation: ""
    property bool searched: false
    property bool loading: true
    property string errorText: ""
    property string errorCode: ""
    property string actionError: ""
    property int viewerIndex: -1

    readonly property bool isAlbum: kind === "album"
    readonly property string heading: isAlbum ? (album ? album.name : "") : qsTr("Favorites")
    readonly property string selectionKey: isAlbum ? "album:" + albumId : "favorites"
    readonly property var orderedIds: posts.map(p => p.id)
    readonly property bool selecting: Selection.revision >= 0 && Selection.snapshot(selectionKey).active
    readonly property int selectedCount: Selection.revision >= 0 ? Selection.selectedIds(selectionKey, orderedIds).length : 0
    readonly property bool hasQueued: items.some(i => i.availability === "queued")
    property int _requestSeq: 0

    // ---- data ----
    function load(applyQuery, applySort) {
        if (applyQuery !== undefined) query = applyQuery;
        if (applySort !== undefined) sort = CollectionData.collectionSort(applySort);
        const seq = ++_requestSeq;
        let q = "q=" + Api.encode(query);
        q += "&sort=" + Api.encode(sort);
        const route = isAlbum ? "/albums/" + Api.encode(albumId) : "/favorites";
        loading = items.length === 0;
        Api.pageData(route, q, function (r) {
            if (seq !== view._requestSeq)
                return;
            view.loading = false;
            if (!r.ok) {
                view.errorText = r.message || qsTr("Could not load this collection");
                view.errorCode = r.code || "";
                return;
            }
            view.errorText = "";
            view.errorCode = "";
            const p = r.data.page || {};
            Library.noteLayout(r.data.layout);
            if (view.isAlbum) {
                view.album = p.album || null;
                view.items = p.posts || [];
            } else {
                view.items = p.favorites || [];
            }
            view.explanation = p.explanation || "";
            view.searched = !!p.searched;
            view.posts = CollectionData.galleryPosts(view.items);
        });
    }

    function reload() { load(); }

    onAlbumIdChanged: if (isAlbum && albumId) { items = []; posts = []; album = null; load(""); }
    Component.onCompleted: load()
    Component.onDestruction: Layers.remove(view)

    Connections {
        target: Library
        function onLibraryChanged() { view.reload(); }
    }

    // ---- suggestions ----
    property var suggestions: []
    property int _suggestSeq: 0

    function lastToken(text) {
        const m = text.match(/(\S+)$/);
        return m ? m[1].replace(/^-/, "") : "";
    }

    function suggest(text) {
        const pattern = lastToken(text);
        if (pattern.length < 2 || text.length === 0 || text.charAt(text.length - 1) === " ") {
            suggestions = [];
            return;
        }
        const seq = ++_suggestSeq;
        const base = isAlbum ? "/api/library/albums/" + Api.encode(albumId) + "/suggestions"
                             : "/api/library/favorites/suggestions";
        Api.callQuiet("GET", base + "?pattern=" + Api.encode(pattern), undefined, function (r) {
            if (seq !== view._suggestSeq || !r.ok)
                return;
            view.suggestions = (r.data && r.data.suggestions) || [];
        });
    }

    function search(text, nextSort) {
        suggestions = [];
        Selection.exit(selectionKey);
        load(text.trim() === "" ? "" : text, nextSort !== undefined ? nextSort : sort);
    }

    // ---- removal ----
    function removePath(id) {
        return isAlbum ? "/api/library/albums/" + Api.encode(albumId) + "/items/" + Api.encode(id)
                       : "/api/library/favorites/" + Api.encode(id);
    }

    function dropLocal(ids) {
        const gone = {};
        ids.forEach(id => gone[id] = true);
        items = items.filter(i => !gone[i.id]);
        posts = posts.filter(p => !gone[p.id]);
        Selection.forgetIds(selectionKey, ids);
        if (isAlbum && album)
            album = Object.assign({}, album, { itemCount: Math.max(0, album.itemCount - ids.length) });
    }

    function offerUndo(count) {
        Library.refreshRemoval(function () {
            Library.offerUndo(count === 0 ? qsTr("Removed from Favorites")
                              : count === 1 ? qsTr("Removed 1 image") : qsTr("Removed %1 images").arg(count));
        });
    }

    function removeIds(ids) {
        if (ids.length === 0)
            return;
        actionError = "";
        let left = ids.length;
        const done = [];
        for (const id of ids) {
            Api.call("DELETE", removePath(id), undefined, function (r) {
                if (r.ok) done.push(id);
                else view.actionError = qsTr("Post could not be removed");
                if (--left === 0) {
                    if (done.length > 0) {
                        view.dropLocal(done);
                        view.offerUndo(done.length);
                        Library.refreshAlbums();
                    }
                }
            });
        }
    }

    // The viewer removed its current post itself.
    function viewerRemoved(id) {
        dropLocal([id]);
        offerUndo(1);
        Library.refreshAlbums();
    }

    function removeSelection() {
        removeIds(Selection.selectedIds(selectionKey, orderedIds));
    }

    // ---- viewer ----
    function openViewer(i) {
        const p = posts[i];
        if (!p || p.availability !== "ready")
            return;
        viewerIndex = i;
    }

    function closeViewer() {
        const i = viewerIndex;
        viewerIndex = -1;
        if (i >= 0 && gallery.item) gallery.item.scrollToIndex(Math.min(i, posts.length - 1));
    }

    function viewerTag(tag, mode) {
        if (mode === "branch") {
            Workspace.branchTag(tag);
            return;
        }
        const next = mode === "append" && query.trim() !== "" ? query.trim() + " " + tag + " " : tag + " ";
        closeViewer();
        pendingText = next;
        search(next);
        Qt.callLater(function () { if (headerField) headerField.forceActiveFocus(); });
    }
    property string pendingText: ""
    property var headerField: null

    // ---- keys ----
    Keys.onPressed: event => {
        if (!viewer && Shortcuts.matches(event, "remove") && selecting) {
            removeSelection();
            event.accepted = true;
        }
    }

    // Edit-menu actions (select all, deselect, remove).
    Connections {
        target: Shortcuts
        enabled: view.visible && view.viewerIndex < 0
        function onTriggered(id) {
            if (id === "select-all" && gallery.item) gallery.item.toggleSelectAll();
            else if (id === "deselect" && view.selecting) Selection.deselectAll(view.selectionKey);
            else if (id === "remove" && view.selecting) view.removeSelection();
        }
    }

    readonly property bool viewer: viewerIndex >= 0

    // ---- layout ----
    Loader {
        id: gallery
        anchors.fill: parent
        sourceComponent: galleryComponent
        onLoaded: item.forceActiveFocus()
    }

    Component {
        id: galleryComponent
        Gallery {
            posts: view.posts
            source: view.kind
            albumId: view.albumId
            selectionKey: view.selectionKey
            loading: view.loading
            exhausted: true
            errorText: view.errorText
            header: headerComponent
            removable: true
            emptyText: view.emptyText
            onOpenPost: i => view.openViewer(i)
            onRetry: view.reload()
            onPostsRemoved: ids => view.galleryRemoved(ids)
            onRemoveRequested: ids => view.removeIds(ids)
            onNotify: message => view.actionError = message
        }
    }

    // The gallery unfavorited posts itself (tile heart, bulk favorite in Favorites): `ids` are the
    // posts that left the collection, empty when unknown (reload).
    function galleryRemoved(ids) {
        if (ids.length === 0) {
            reload();
            offerUndo(0);
            return;
        }
        dropLocal(ids);
        offerUndo(ids.length);
        Library.refreshAlbums();
    }

    readonly property string emptyText: {
        if (loading || errorText !== "" || explanation !== "")
            return "";
        if (searched && query.trim() !== "")
            return qsTr("No results");
        if (items.length > 0)
            return qsTr("Images appear here after they download.");
        return isAlbum ? qsTr("No posts in this album.") : qsTr("No favorites yet");
    }

    Component {
        id: headerComponent
        ColumnLayout {
            id: head
            width: view.width
            spacing: 10

            Item { Layout.preferredHeight: 6 }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 26
                Layout.rightMargin: 26
                Text {
                    Layout.fillWidth: true
                    text: view.heading
                    elide: Text.ElideRight
                    color: Theme.text
                    font.pixelSize: 22
                    font.weight: Font.Medium
                    font.family: Theme.fontFamily
                    Accessible.role: Accessible.Heading
                }
                PbButton {
                    visible: view.isAlbum && view.album !== null
                    text: qsTr("Delete album")
                    variant: "quiet"
                    iconName: "trash"
                    onClicked: confirmDelete.open()
                }
            }

            // Search row
            RowLayout {
                visible: !view.selecting
                Layout.fillWidth: true
                Layout.leftMargin: 26
                Layout.rightMargin: 26
                spacing: 8

                PbTextField {
                    id: searchField
                    Layout.fillWidth: true
                    Layout.maximumWidth: 640
                    implicitHeight: 38
                    leadingIcon: "search"
                    placeholderText: view.isAlbum ? qsTr("Search this album…") : qsTr("Search favorites…")
                    Accessible.name: qsTr("Collection search")
                    text: view.pendingText !== "" ? view.pendingText : view.query
                    Component.onCompleted: view.headerField = searchField
                    onTextEdited: { view.pendingText = ""; view.suggest(text); suggestPopup.refresh(); }
                    onAccepted: view.search(text)
                    Keys.onDownPressed: if (suggestPopup.visible) suggestList.incrementCurrentIndex()
                    Keys.onUpPressed: if (suggestPopup.visible) suggestList.decrementCurrentIndex()
                    Keys.onTabPressed: event => {
                        if (suggestPopup.visible && suggestList.currentIndex >= 0) {
                            suggestPopup.choose(view.suggestions[suggestList.currentIndex].name);
                            event.accepted = true;
                        } else event.accepted = false;
                    }
                    Keys.onEscapePressed: event => { if (suggestPopup.visible) { view.suggestions = []; event.accepted = true; } else event.accepted = false; }

                    Popup {
                        id: suggestPopup
                        y: searchField.height + 4
                        width: searchField.width
                        padding: 6
                        focus: false
                        closePolicy: Popup.CloseOnPressOutside
                        visible: view.suggestions.length > 0 && searchField.activeFocus
                        function refresh() { suggestList.currentIndex = -1; }
                        function choose(name) {
                            const t = searchField.text;
                            const m = t.match(/(\S+)$/);
                            const neg = m && m[1].charAt(0) === "-" ? "-" : "";
                            searchField.text = (m ? t.slice(0, t.length - m[1].length) : t) + neg + name + " ";
                            view.suggestions = [];
                            searchField.forceActiveFocus();
                        }
                        background: PopupSurface { radius: Theme.radiusPopup; color: Theme.popupBg; border.color: Theme.popupBorder }
                        contentItem: ListView {
                            id: suggestList
                            implicitHeight: Math.min(contentHeight, 260)
                            model: view.suggestions
                            clip: true
                            currentIndex: -1
                            delegate: Rectangle {
                                required property var modelData
                                required property int index
                                width: suggestList.width
                                height: 30
                                radius: Theme.radiusMenuItem
                                color: ListView.isCurrentItem || ma.containsMouse ? Theme.popupHover : "transparent"
                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    Text { Layout.fillWidth: true; text: modelData.name; elide: Text.ElideRight
                                           color: Theme.text; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                                    Text { text: modelData.count; color: Theme.textFaint; font.pixelSize: 11; font.family: Theme.fontFamily }
                                }
                                MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; onClicked: suggestPopup.choose(modelData.name) }
                            }
                        }
                    }
                }
                PbButton { text: qsTr("Search"); variant: "primary"; onClicked: view.search(searchField.text) }
                PbComboBox {
                    id: sortBox
                    implicitWidth: 150
                    model: CollectionData.sorts
                    currentIndex: Math.max(0, CollectionData.sorts.indexOf(view.sort))
                    Accessible.name: qsTr("Sort")
                    onActivated: view.search(searchField.text, CollectionData.sorts[currentIndex])
                }
                Item { Layout.fillWidth: true }
            }

            // Selection bar
            RowLayout {
                visible: view.selecting
                Layout.fillWidth: true
                Layout.leftMargin: 26
                Layout.rightMargin: 26
                Layout.preferredHeight: 38
                spacing: 8
                IconButton { iconName: "x"; label: qsTr("Exit selection"); onClicked: Selection.exit(view.selectionKey) }
                Text {
                    text: qsTr("%1 selected").arg(view.selectedCount)
                    color: Theme.text
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                PbButton { text: qsTr("Deselect all"); variant: "quiet"; onClicked: Selection.deselectAll(view.selectionKey) }
                Item { Layout.fillWidth: true }
                IconButton {
                    id: albumButton
                    iconName: "book-image"
                    label: qsTr("Add to album")
                    onClicked: if (gallery.item) gallery.item.bulkAlbum(albumButton)
                }
                IconButton { iconName: "heart"; label: qsTr("Favorite"); onClicked: if (gallery.item) gallery.item.bulkFavorite() }
                IconButton { iconName: "download"; label: qsTr("Download"); onClicked: if (gallery.item) gallery.item.bulkDownload() }
                IconButton {
                    iconName: "trash"
                    label: view.isAlbum ? qsTr("Remove from album") : qsTr("Remove from Favorites")
                    tone: "danger"
                    onClicked: view.removeSelection()
                }
            }

            Text {
                visible: view.actionError.length > 0
                Layout.leftMargin: 26
                text: view.actionError
                color: Theme.danger
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
            Text {
                visible: view.explanation.length > 0
                Layout.leftMargin: 26
                Layout.rightMargin: 26
                Layout.fillWidth: true
                text: view.explanation
                wrapMode: Text.Wrap
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }
        }
    }

    ConfirmDialog {
        id: confirmDelete
        title: qsTr("Delete this album?")
        message: qsTr("Posts that belong to no other album and are not favorites are removed from the library.")
        confirmText: qsTr("Delete album")
        danger: true
        onAccepted: {
            Api.call("DELETE", "/api/library/albums/" + Api.encode(view.albumId), undefined, function (r) {
                if (!r.ok) {
                    Toasts.show(r.message || qsTr("Album could not be deleted"), { tone: "info" });
                    return;
                }
                Library.refresh();
                Library.libraryChanged();
                if (!Router.back())
                    Router.go("albums");
                else if (Router.page === "album")
                    Router.go("albums");
            });
        }
    }

    // Not found / error full-page state.
    EmptyState {
        anchors.fill: parent
        visible: view.errorCode === "NOT_FOUND" || view.errorCode === "NOT_AUTHORIZED"
        iconName: "book-image"
        title: qsTr("Album not found")
        PbButton { text: qsTr("Back to albums"); variant: "primary"; onClicked: Router.go("albums") }
    }

    // Viewer overlay
    Loader {
        id: viewerLoader
        anchors.fill: parent
        active: view.viewerIndex >= 0 && view.posts.length > 0
        sourceComponent: Viewer {
            posts: view.posts
            index: Math.min(view.viewerIndex, view.posts.length - 1)
            source: view.kind
            albumId: view.albumId
            viewKey: view.selectionKey
            focus: true
            onIndexMoved: i => view.viewerIndex = i
            onCloseRequested: view.closeViewer()
            onRemoved: id => view.viewerRemoved(id)
            onTagActivated: (tag, mode) => view.viewerTag(tag, mode)
            Component.onCompleted: forceActiveFocus()
        }
    }
}
