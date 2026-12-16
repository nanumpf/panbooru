import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Album picker popover (UI Decisions section 6): searchable album list with a check mark on the
// albums the posts are in (a dash when only some of them are), immediate membership changes, inline
// album creation and "Use as target" for the exploration view that opened it.
//
//   AlbumPicker { id: picker }
//   picker.openFor(anchorItem, dragPosts, { viewId: "...", whole: false, selectionKey: "..." })
//
// With `at: Qt.point(x, y)` (in anchorItem's coordinates) it opens at that point like a context
// menu instead of below the item: where the menu that led to it was.
// `dragPosts`: maps shaped like QuickAlbum.dragPost(post). With `whole: true` (a whole-query
// selection) the list is a plain menu: choosing an album starts the background import for the
// selection `selectionKey`. Signals: `changed()` after memberships changed, `created(albumId)`.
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
    property bool creating: false
    property string filterText: ""

    // Dense rows: 28 px high with a 20 px cover; labels of rows without a checkbox start at labelX.
    readonly property int rowHeight: 28
    readonly property int coverSize: 20
    readonly property int labelX: 32

    signal changed()
    signal created(string albumId)

    readonly property var target: viewId ? QuickAlbum.target(viewId) : ({})
    readonly property var visibleAlbums: {
        const q = filterText.trim().toLowerCase();
        return q ? albums.filter(a => a.name.toLowerCase().indexOf(q) >= 0) : albums;
    }


    function openFor(item, dragPosts, options) {
        const o = options || {};
        posts = dragPosts || [];
        whole = o.whole === true;
        selectionKey = o.selectionKey || "";
        viewId = o.viewId || "";
        message = "";
        creating = false;
        filterText = "";
        albums = [];
        memberships = [];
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

    function refresh() {
        const key = JSON.stringify(posts.map(p => p.remoteId || p.itemId));
        QuickAlbum.loadChoices(whole ? [] : posts, function (result) {
            if (!result || key !== JSON.stringify(root.posts.map(p => p.remoteId || p.itemId)))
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

    function stateOf(albumId) {
        const n = countIn(albumId);
        if (n > 0 && n === posts.length)
            return Qt.Checked;
        return n > 0 ? Qt.PartiallyChecked : Qt.Unchecked;
    }

    function toggleAlbum(albumId, done) {
        if (busy || whole) return;
        busy = true;
        message = "";
        QuickAlbum.applyChoice(albumId, posts, memberships, function (result) {
            if (result === "failed")
                root.message = qsTr("Album could not be updated");
            root.refreshThen(function () {
                root.busy = false;
                root.changed();
                if (done) done();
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
        if (!viewId || busy) return;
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

    function createAlbum() {
        if (busy) return;
        busy = true;
        QuickAlbum.createAlbum(nameField.text, function (result) {
            root.busy = false;
            if (!result.id) {
                root.message = result.message;
                return;
            }
            nameField.text = "";
            root.message = "";
            root.creating = false;
            root.created(result.id);
            if (root.whole) root.addQuery(result.id);
            else root.toggleAlbum(result.id);
        });
    }

    onOpened: Layers.push(root, function () { root.closeExplicit(); })
    onClosed: Layers.remove(root)

    ColumnLayout {
        id: column
        width: 240
        spacing: 4

        Text {
            textFormat: Text.PlainText
            Layout.leftMargin: 8
            Layout.topMargin: 2
            text: root.whole ? qsTr("Add matching posts") : qsTr("Albums")
            color: Theme.textMuted
            font.pixelSize: 12
            font.weight: Font.DemiBold
            font.family: Theme.fontFamily
        }

        PbTextField {
            visible: root.albums.length > 7
            Layout.fillWidth: true
            implicitHeight: 30
            placeholderText: qsTr("Search albums")
            leadingIcon: "search"
            text: root.filterText
            onTextChanged: root.filterText = text
        }

        ListView {
            id: list
            WheelScroller { flickable: list }
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 280)
            visible: root.visibleAlbums.length > 0
            clip: true
            model: root.visibleAlbums
            boundsBehavior: Flickable.StopAtBounds
            // A row is the 20 px cover 4 from the left, top and bottom, the name at labelX and, when
            // the posts are in the album, a check mark 6 from the right (a dash when only some
            // are). The whole row toggles. "Use as target" sits left of the mark and shows while
            // the row is hovered, focused or the target.
            delegate: Item {
                id: albumRow
                required property var modelData
                readonly property var face: CollectionData.albumFace(modelData)
                readonly property int membership: !root.whole && root.memberships.length >= 0
                    ? root.stateOf(modelData.id) : Qt.Unchecked
                readonly property bool targetable: !root.whole && root.viewId !== ""
                readonly property int markInset: (height - Theme.menuIconSize) / 2
                width: ListView.view.width
                height: root.rowHeight

                HoverHandler { id: rowHover }

                AbstractButton {
                    id: rowButton
                    objectName: "pickerRow"
                    anchors.fill: parent
                    padding: 0
                    hoverEnabled: true
                    text: albumRow.modelData.name
                    Accessible.name: text
                    Accessible.role: root.whole ? Accessible.Button : Accessible.CheckBox
                    Accessible.checkable: !root.whole
                    Accessible.checked: albumRow.membership === Qt.Checked
                    background: Rectangle {
                        radius: Theme.radiusMenuItem
                        color: rowButton.down ? Theme.buttonPressed
                            : rowHover.hovered ? Theme.popupHover : "transparent"
                        FocusRing { shown: rowButton.visualFocus; baseRadius: Theme.radiusMenuItem }
                    }
                    contentItem: Item {
                        AlbumCover {
                            objectName: "pickerCover"
                            x: (rowButton.height - height) / 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: root.coverSize
                            height: root.coverSize
                            source: CollectionData.faceSource(albumRow.face)
                            blurred: CollectionData.faceBlurred(albumRow.face)
                        }
                        Text {
                            textFormat: Text.PlainText
                            objectName: "pickerLabel"
                            x: root.labelX
                            width: parent.width - x - (root.whole ? 10
                                : albumRow.markInset + Theme.menuIconSize + 8
                                  + (albumRow.targetable ? pickerTarget.width + 4 : 0))
                            anchors.verticalCenter: parent.verticalCenter
                            text: rowButton.text
                            color: Theme.text
                            elide: Text.ElideRight
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                        }
                        Icon {
                            objectName: "pickerCheck"
                            visible: albumRow.membership === Qt.Checked
                            x: parent.width - width - albumRow.markInset
                            anchors.verticalCenter: parent.verticalCenter
                            name: "check"
                            size: Theme.menuIconSize
                            color: Theme.accent
                        }
                        Rectangle {
                            objectName: "pickerPartial"
                            visible: albumRow.membership === Qt.PartiallyChecked
                            x: parent.width - albumRow.markInset - (Theme.menuIconSize + width) / 2
                            anchors.verticalCenter: parent.verticalCenter
                            width: 10
                            height: 2
                            radius: 1
                            color: Theme.accent
                        }
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    onClicked: {
                        if (root.whole) root.addQuery(albumRow.modelData.id);
                        else root.toggleAlbum(albumRow.modelData.id);
                    }
                }
                IconButton {
                    id: pickerTarget
                    objectName: "pickerTarget"
                    anchors.right: parent.right
                    anchors.rightMargin: albumRow.markInset + Theme.menuIconSize + 4
                    anchors.verticalCenter: parent.verticalCenter
                    visible: albumRow.targetable
                    opacity: active || rowHover.hovered || activeFocus ? 1 : 0
                    iconName: "target"
                    iconSize: 14
                    implicitWidth: 24
                    implicitHeight: 24
                    active: root.target.id === albumRow.modelData.id
                    label: active ? qsTr("Stop using as target") : qsTr("Use as target")
                    iconColor: active ? Theme.green : Theme.textMuted
                    onClicked: root.armTarget(albumRow.modelData)
                }
            }
        }

        Text {
            visible: root.loaded && root.albums.length === 0
            Layout.leftMargin: 8
            text: qsTr("No albums yet")
            color: Theme.textFaint
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }
        Text {
            visible: root.loaded && root.albums.length > 0 && root.visibleAlbums.length === 0
            Layout.leftMargin: 8
            text: qsTr("No results")
            color: Theme.textFaint
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.separator
        }

        // The icon 6 from the left, top and bottom, the label at labelX.
        AbstractButton {
            id: createButton
            objectName: "pickerCreate"
            visible: !root.creating
            Layout.fillWidth: true
            implicitHeight: root.rowHeight
            padding: 0
            hoverEnabled: true
            text: qsTr("Create album")
            Accessible.name: text
            background: Rectangle {
                radius: Theme.radiusMenuItem
                color: createButton.down ? Theme.buttonPressed : createButton.hovered ? Theme.popupHover : "transparent"
                FocusRing { shown: createButton.visualFocus; baseRadius: Theme.radiusMenuItem }
            }
            contentItem: Item {
                Icon {
                    objectName: "pickerCreateIcon"
                    x: (createButton.height - size) / 2
                    anchors.verticalCenter: parent.verticalCenter
                    name: "plus"
                    size: Theme.menuIconSize
                }
                Text {
                    textFormat: Text.PlainText
                    objectName: "pickerCreateLabel"
                    x: root.labelX
                    anchors.verticalCenter: parent.verticalCenter
                    text: createButton.text
                    color: Theme.text
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
            }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            onClicked: {
                root.creating = true;
                nameField.forceActiveFocus();
            }
        }

        RowLayout {
            visible: root.creating
            Layout.fillWidth: true
            spacing: 6
            PbTextField {
                id: nameField
                Layout.fillWidth: true
                implicitHeight: 28
                placeholderText: qsTr("Album name")
                maximumLength: 80
                Accessible.name: qsTr("New album title")
                onAccepted: root.createAlbum()
                Keys.onEscapePressed: event => {
                    if (text.length > 0 || root.creating) {
                        root.creating = false;
                        text = "";
                        event.accepted = true;
                    }
                }
            }
            PbButton {
                text: qsTr("Create")
                variant: "primary"
                implicitHeight: 28
                leftPadding: 12
                rightPadding: 12
                enabled: !root.busy
                onClicked: root.createAlbum()
            }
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
