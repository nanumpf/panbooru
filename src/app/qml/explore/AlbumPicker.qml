import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Album picker popover (UI Decisions section 6). A "Find or create album" field on top, then the
// albums the posts are in, a separator line and the other albums. Clicking a row adds the posts to
// that album or removes them; the row moves to the other side of the line. Each row's right edge
// holds the view's quick add button (the album S and the tile button add to without opening the
// picker): always shown, green, on the quick add album, and on the hovered row elsewhere (with
// fingers, on every row). Typing a name no album has offers "Create album “name”" as the last row.
//
//   AlbumPicker { id: picker }
//   picker.openFor(anchorItem, dragPosts, { viewId: "...", whole: false, selectionKey: "..." })
//
// With `at: Qt.point(x, y)` (in anchorItem's coordinates) it opens at that point like a context
// menu instead of below the item: where the menu that led to it was.
// `dragPosts`: maps shaped like QuickAlbum.dragPost(post). With `whole: true` (a whole-query
// selection) the list is a plain menu: choosing an album starts the background import for the
// selection `selectionKey`. Signals: `changed()` after memberships changed, `created(albumId)`.
//
// Changes show at once; the saves run one after another in the background, so quick clicks on
// several albums all count. A failed save puts the row back and shows a message.
Popover {
    id: root

    property var posts: []
    property bool whole: false
    property string selectionKey: ""
    property string viewId: ""

    property var albums: []
    property var memberships: []
    property bool busy: false
    property bool loaded: false
    property string message: ""
    property string filterText: ""

    // Album id -> Qt.Checked / Qt.Unchecked for changes that are shown but not saved yet.
    property var pending: ({})
    property var _queue: []

    // The row under the pointer or chosen with Up/Down: index into `entries`, -1 for none.
    property int highlighted: -1
    // The album the keys chose or Enter acted on, "" when the pointer chose or none is: the
    // highlight follows it when the rows are regrouped, so that Enter twice takes it back out.
    property string _keyAlbum: ""
    // Where the pointer was then: rows that come under it while it rests do not take the highlight.
    property point _restingAt

    // Dense rows: 28 px high (48 on the phone) with a 20 px cover as far from the left as from the
    // top and bottom; labels at labelX.
    readonly property int rowHeight: Math.max(28, Theme.touchTarget)
    readonly property int coverSize: 20
    readonly property int labelX: rowHeight + 4
    readonly property int separatorHeight: 9

    signal changed()
    signal created(string albumId)

    readonly property var target: viewId ? QuickAlbum.target(viewId) : ({})
    readonly property bool targetable: !whole && viewId !== ""
    readonly property string query: filterText.trim()

    // The rows: albums the posts are in (fully or partly), a separator, the others, and the
    // create row while the query names no album.
    readonly property var entries: {
        const q = query.toLowerCase();
        const shown = q ? albums.filter(a => a.name.toLowerCase().indexOf(q) >= 0) : albums;
        const inside = [];
        const outside = [];
        for (const a of shown) {
            if (!whole && stateOf(a.id) !== Qt.Unchecked)
                inside.push({ kind: "album", album: a, inside: true });
            else
                outside.push({ kind: "album", album: a, inside: false });
        }
        const out = inside.slice();
        if (inside.length > 0 && outside.length > 0)
            out.push({ kind: "separator" });
        for (const e of outside)
            out.push(e);
        if (q && loaded && !albums.some(a => a.name.trim().toLowerCase() === q))
            out.push({ kind: "create", name: query });
        return out;
    }

    onEntriesChanged: {
        list.show(entries);
        if (_keyAlbum !== "")
            highlighted = entries.findIndex(e => e.kind === "album" && e.album.id === _keyAlbum);
        else if (highlighted >= entries.length || (highlighted >= 0 && entries[highlighted].kind === "separator"))
            highlighted = -1;
    }
    // Typing highlights the first match (after the rows have followed the text).
    onFilterTextChanged: Qt.callLater(function () {
        list.positionViewAtBeginning();
        root._highlight(root.query ? root._step(-1, 1) : -1);
    })

    function _highlight(index) {
        highlighted = index;
        const e = entries[index];
        _keyAlbum = e && e.kind === "album" ? e.album.id : "";
        _restingAt = pointer.point.scenePosition;
    }

    function openFor(item, dragPosts, options) {
        const o = options || {};
        posts = dragPosts || [];
        whole = o.whole === true;
        selectionKey = o.selectionKey || "";
        viewId = o.viewId || "";
        message = "";
        filterText = "";
        albums = [];
        memberships = [];
        pending = ({});
        _queue = [];
        _highlight(-1);
        loaded = false;
        if (!whole && posts.length === 0)
            return;
        refresh();
        anchor = item;
        opener = item;
        pointMode = o.at !== undefined;
        if (pointMode)
            _capture(item, o.at.x, o.at.y);
        else
            _capture(item);
        open();
    }

    function toggleFor(item, dragPosts, options) {
        if (opened || visible) {
            closeExplicit();
            return;
        }
        openFor(item, dragPosts, options);
    }

    function _postsKey() {
        return JSON.stringify(posts.map(p => p.remoteId || p.itemId));
    }

    function refresh() {
        const key = _postsKey();
        QuickAlbum.loadChoices(whole ? [] : posts, function (result) {
            if (!result || key !== root._postsKey())
                return;
            root.albums = result.albums;
            root.memberships = result.memberships;
            root.loaded = true;
        });
    }

    function countIn(albumId) {
        const seen = {};
        let count = 0;
        for (const row of memberships) {
            if (row.albumId === albumId && !seen[row.itemId]) {
                seen[row.itemId] = true;
                ++count;
            }
        }
        return count;
    }

    function savedStateOf(albumId) {
        const n = countIn(albumId);
        if (n > 0 && n === posts.length)
            return Qt.Checked;
        return n > 0 ? Qt.PartiallyChecked : Qt.Unchecked;
    }

    function stateOf(albumId) {
        const p = pending[albumId];
        return p !== undefined ? p : savedStateOf(albumId);
    }

    /** Add the posts to the album (remove them when all are in it). Shown at once, saved in order. */
    function toggleAlbum(albumId) {
        if (whole) return;
        message = "";
        const next = Object.assign({}, pending);
        next[albumId] = stateOf(albumId) === Qt.Checked ? Qt.Unchecked : Qt.Checked;
        pending = next;
        _queue.push(albumId);
        _pump();
    }

    function _pump() {
        if (busy || _queue.length === 0) return;
        busy = true;
        const albumId = _queue.shift();
        const key = _postsKey();
        // applyChoice adds unless every post is already in the album, so the saves replay the
        // clicks in order against the saved state.
        QuickAlbum.applyChoice(albumId, posts, memberships, function (result) {
            if (key !== root._postsKey()) { root.busy = false; root._pump(); return; }
            if (result === "failed")
                root.message = qsTr("Album could not be updated");
            root.refreshThen(function () {
                root.busy = false;
                if (root._queue.indexOf(albumId) < 0) {
                    const next = Object.assign({}, root.pending);
                    delete next[albumId];
                    root.pending = next;
                }
                root.changed();
                root._pump();
            });
        });
    }

    function refreshThen(next) {
        QuickAlbum.loadChoices(whole ? [] : posts, function (result) {
            if (result) {
                root.albums = result.albums;
                root.memberships = result.memberships;
            }
            next();
        });
    }

    function armTarget(album) {
        if (!targetable) return;
        if (target.id === album.id) {
            Selection.clearQuickTarget(viewId);
            return;
        }
        Selection.setQuickTarget(viewId, album.id, album.name);
        if (stateOf(album.id) !== Qt.Checked)
            toggleAlbum(album.id);
    }

    function addQuery(albumId) {
        if (!whole || busy || !selectionKey) return;
        const body = Selection.importRequest(selectionKey,
            { operation: "add", destination: "album", albumId: albumId });
        if (!body) return;
        busy = true;
        AlbumsController.importInto(body, function (r) {
            root.busy = false;
            if (!r.ok) {
                root.message = qsTr("Album could not be updated");
                return;
            }
            QuickAlbum.invalidate();
            Library.refresh();
            root.changed();
            root.closeExplicit();
        });
    }

    property bool _creating: false
    function createAlbum(name) {
        if (_creating || (whole && busy)) return;
        _creating = true;
        QuickAlbum.createAlbum(name, function (result) {
            root._creating = false;
            if (!result.id) {
                root.message = result.message;
                return;
            }
            root.message = "";
            root.filterText = "";
            root.created(result.id);
            if (root.whole) root.addQuery(result.id);
            else root.toggleAlbum(result.id);
        });
    }

    function activate(index) {
        const e = entries[index];
        if (!e) return;
        if (e.kind === "create") createAlbum(e.name);
        else if (e.kind === "album" && whole) addQuery(e.album.id);
        else if (e.kind === "album") toggleAlbum(e.album.id);
    }

    /** Enter: acts on the highlighted row, whichever way it was chosen, and follows its album. */
    function activateHighlighted() {
        _highlight(highlighted);
        activate(highlighted);
        if (highlighted >= 0)
            list.positionViewAtIndex(highlighted, ListView.Contain);
    }

    // The next row that can be chosen from `from` in direction `dir` (1 or -1); `from` if none.
    function _step(from, dir) {
        for (let i = from + dir; i >= 0 && i < entries.length; i += dir) {
            if (entries[i].kind !== "separator")
                return i;
        }
        return from;
    }

    function moveHighlight(dir) {
        const start = highlighted < 0 && dir < 0 ? entries.length : highlighted;
        _highlight(_step(start, dir));
        if (highlighted >= 0)
            list.positionViewAtIndex(highlighted, ListView.Contain);
    }

    onOpened: {
        Layers.push(root, function () { root.closeExplicit(); });
        // Not on the phone: focusing the field would bring up the keyboard over the list.
        if (!Shell.compact)
            findField.forceActiveFocus();
    }
    onClosed: Layers.remove(root)

    ColumnLayout {
        id: column
        HoverHandler { id: pointer }
        width: Shell.compact ? 280 : 240 // the larger rows leave as much for the names
        spacing: 4

        Text {
            textFormat: Text.PlainText
            visible: root.whole
            Layout.leftMargin: 8
            Layout.topMargin: 2
            text: qsTr("Add matching posts")
            color: Theme.textMuted
            font.pixelSize: 12
            font.weight: Font.DemiBold
            font.family: Theme.fontFamily
        }

        PbTextField {
            id: findField
            objectName: "pickerFind"
            Layout.fillWidth: true
            implicitHeight: Math.max(28, Theme.touchTarget)
            placeholderText: qsTr("Find or create album")
            Accessible.name: placeholderText
            leadingIcon: "search"
            maximumLength: 80
            text: root.filterText
            onTextChanged: root.filterText = text
            Keys.onUpPressed: root.moveHighlight(-1)
            Keys.onDownPressed: root.moveHighlight(1)
            Keys.onReturnPressed: root.activateHighlighted()
            Keys.onEnterPressed: root.activateHighlighted()
            Keys.onEscapePressed: event => {
                // The first Escape clears the field, the next one closes the picker.
                if (text.length > 0) {
                    root.filterText = "";
                    event.accepted = true;
                } else {
                    event.accepted = false;
                }
            }
        }

        ListView {
            id: list
            WheelScroller { id: wheel; flickable: list }
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 320)
            visible: root.entries.length > 0
            clip: true
            // Set by show(): a new list of rows would otherwise start at its top again.
            model: []
            /// Shows `rows` with the first album in view that keeps its side of the line where it
            /// was. By row, not by contentY: ListView only estimates where rows far down are.
            function show(rows) {
                const old = model, y = contentY;
                let to = -1, offset = 0;
                if (contentY > originY) {
                    for (let i = indexAt(1, contentY + 1); to < 0 && i >= 0 && i < old.length; ++i) {
                        const row = itemAtIndex(i);
                        if (!row || row.y >= contentY + height)
                            break;
                        if (old[i].kind !== "album")
                            continue;
                        to = rows.findIndex(e => e.kind === "album" && e.album.id === old[i].album.id
                                                 && e.inside === old[i].inside);
                        offset = contentY - row.y;
                    }
                }
                model = rows;
                if (to < 0)
                    return;
                forceLayout();
                positionViewAtIndex(to, ListView.Beginning);
                contentY = itemAtIndex(to).y + offset;
                returnToBounds();
                wheel.shift(contentY - y);
            }
            boundsBehavior: Flickable.StopAtBounds
            // A row is the 20 px cover 4 from the left, top and bottom and the name at labelX; the
            // quick add button sits 2 from the right, top and bottom. The create row has a plus
            // icon in the cover's place. A separator is a 1 px line with 4 above and below.
            delegate: Item {
                id: entry
                required property var modelData
                required property int index
                readonly property string kind: modelData.kind
                readonly property var album: kind === "album" ? modelData.album : null
                readonly property var face: album ? CollectionData.albumFace(album) : null
                readonly property int membership: album && !root.whole && root.memberships.length >= 0
                    ? root.stateOf(album.id) : Qt.Unchecked
                readonly property bool hot: root.highlighted === index
                readonly property bool isTarget: album !== null && root.target.id === album.id
                /// Clicked: the choice is the pointer's now, not the keys'.
                function takeOver() {
                    root._keyAlbum = "";
                    root.highlighted = rowHover.hovered ? index : -1;
                }
                width: ListView.view.width
                height: kind === "separator" ? root.separatorHeight : root.rowHeight

                Rectangle {
                    objectName: "pickerSeparator"
                    visible: entry.kind === "separator"
                    x: 8
                    width: parent.width - 16
                    height: 1
                    anchors.verticalCenter: parent.verticalCenter
                    color: Theme.separator
                }

                HoverHandler {
                    id: rowHover
                    enabled: entry.kind !== "separator"
                    onHoveredChanged: {
                        const p = point.scenePosition;
                        if (!hovered || root._keyAlbum !== ""
                                && p.x === root._restingAt.x && p.y === root._restingAt.y)
                            return;
                        root._keyAlbum = "";
                        root.highlighted = entry.index;
                    }
                }

                AbstractButton {
                    id: rowButton
                    objectName: entry.kind === "create" ? "pickerCreate" : "pickerRow"
                    visible: entry.kind !== "separator"
                    anchors.fill: parent
                    padding: 0
                    hoverEnabled: true
                    focusPolicy: Qt.NoFocus
                    text: entry.kind === "create" ? qsTr("Create album “%1”").arg(entry.modelData.name)
                        : entry.album ? entry.album.name : ""
                    Accessible.name: text
                    Accessible.role: root.whole || entry.kind === "create" ? Accessible.Button : Accessible.CheckBox
                    Accessible.checkable: !root.whole && entry.kind === "album"
                    Accessible.checked: entry.membership === Qt.Checked
                    background: Rectangle {
                        radius: Theme.radiusMenuItem
                        color: rowButton.down ? Theme.buttonPressed
                            : entry.hot ? Theme.popupHover : "transparent"
                    }
                    contentItem: Item {
                        AlbumCover {
                            objectName: "pickerCover"
                            visible: entry.kind === "album"
                            x: (rowButton.height - height) / 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: root.coverSize
                            height: root.coverSize
                            source: entry.face ? CollectionData.faceSource(entry.face) : ""
                            blurred: entry.face ? CollectionData.faceBlurred(entry.face) : false
                        }
                        Icon {
                            objectName: "pickerCreateIcon"
                            visible: entry.kind === "create"
                            x: (rowButton.height - size) / 2
                            anchors.verticalCenter: parent.verticalCenter
                            name: "plus"
                            size: Theme.menuIconSize
                        }
                        Text {
                            id: nameText
                            textFormat: Text.PlainText
                            objectName: entry.kind === "create" ? "pickerCreateLabel" : "pickerLabel"
                            x: root.labelX
                            readonly property real room: parent.width - x - (root.targetable && entry.kind === "album"
                                ? pickerTarget.width + 2 + 4 : 8)
                            width: Math.min(implicitWidth, room - (countText.visible ? countText.implicitWidth + 6 : 0))
                            anchors.verticalCenter: parent.verticalCenter
                            text: rowButton.text
                            color: Theme.text
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                        }
                        // Some of the selected posts are in the album: how many.
                        Text {
                            id: countText
                            objectName: "pickerCount"
                            textFormat: Text.PlainText
                            visible: entry.membership === Qt.PartiallyChecked
                            x: nameText.x + nameText.width + 6
                            anchors.baseline: nameText.baseline
                            text: visible ? qsTr("%1 of %2").arg(root.countIn(entry.album.id)).arg(root.posts.length) : ""
                            color: Theme.textMuted
                            font.pixelSize: 12
                            font.family: Theme.fontFamily
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    onClicked: {
                        entry.takeOver();
                        root.activate(entry.index);
                    }
                }
                IconButton {
                    id: pickerTarget
                    objectName: "pickerTarget"
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.targetable && entry.kind === "album"
                    // No finger hovers: always drawn where one may tap it.
                    opacity: Shell.touch || active || entry.hot || activeFocus ? 1 : 0
                    iconName: "target"
                    iconSize: 14
                    implicitWidth: Math.max(24, Theme.touchTarget)
                    implicitHeight: implicitWidth
                    active: entry.isTarget
                    label: active ? qsTr("Stop quick add") : qsTr("Quick add here")
                    shortcut: Shortcuts.revision >= 0 ? Shortcuts.label("album") : ""
                    iconColor: active ? Theme.green : Theme.textMuted
                    onClicked: {
                        entry.takeOver();
                        root.armTarget(entry.album);
                    }
                }
            }
        }

        Text {
            visible: root.loaded && root.albums.length === 0 && root.query === ""
            Layout.leftMargin: 8
            Layout.bottomMargin: 2
            text: qsTr("Type a name to create an album")
            color: Theme.textMuted
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }

        Text {
            textFormat: Text.PlainText
            visible: root.message !== ""
            Layout.fillWidth: true
            Layout.leftMargin: 8
            text: root.message
            color: Theme.danger
            wrapMode: Text.Wrap
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }
    }
}
