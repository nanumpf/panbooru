import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Album picker popover (UI Decisions section 6): searchable album list with checkboxes
// (indeterminate when some of the posts are in the album), immediate membership changes, inline
// album creation and "Use as target" for the exploration view that opened it.
//
//   AlbumPicker { id: picker }
//   picker.openFor(anchorItem, dragPosts, { viewId: "...", whole: false, selectionKey: "..." })
//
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
        pointMode = false;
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
            delegate: RowLayout {
                id: albumRow
                required property var modelData
                readonly property var face: CollectionData.albumFace(modelData)
                width: ListView.view.width
                spacing: 2
                // The cover 4 from the left, top and bottom; the name at labelX.
                Item {
                    objectName: "pickerQueryRow"
                    visible: root.whole
                    Layout.fillWidth: true
                    implicitHeight: root.rowHeight
                    Rectangle {
                        anchors.fill: parent
                        radius: Theme.radiusMenuItem
                        color: wholeArea.containsMouse ? Theme.popupHover : "transparent"
                    }
                    AlbumCover {
                        objectName: "pickerQueryCover"
                        x: (parent.height - height) / 2
                        anchors.verticalCenter: parent.verticalCenter
                        width: root.coverSize
                        height: root.coverSize
                        source: CollectionData.faceSource(albumRow.face)
                        blurred: CollectionData.faceBlurred(albumRow.face)
                    }
                    Text {
                        objectName: "pickerQueryLabel"
                        anchors.verticalCenter: parent.verticalCenter
                        x: root.labelX
                        width: parent.width - x - 10
                        text: albumRow.modelData.name
                        color: Theme.text
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                    MouseArea {
                        id: wholeArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.addQuery(albumRow.modelData.id)
                    }
                }
                // The menu's hover fill: the 16 px box 6 from the left, top and bottom, the cover
                // 4 from the top and bottom.
                PbCheckBox {
                    id: box
                    objectName: "pickerBox"
                    visible: !root.whole
                    Layout.fillWidth: true
                    implicitHeight: root.rowHeight
                    tristate: true
                    boxSize: 16
                    spacing: 8
                    text: albumRow.modelData.name
                    checkState: root.memberships.length >= 0 ? root.stateOf(albumRow.modelData.id) : Qt.Unchecked
                    nextCheckState: function () { return box.checkState; }
                    enabled: !root.busy
                    // Checkbox, then the album's cover, then its name.
                    background: Rectangle {
                        radius: Theme.radiusMenuItem
                        color: box.hovered && box.enabled ? Theme.popupHover : "transparent"
                    }
                    contentItem: Item {
                        implicitHeight: root.coverSize
                        implicitWidth: name.x + name.implicitWidth
                        AlbumCover {
                            objectName: "pickerCover"
                            x: box.indicator.width + box.spacing
                            anchors.verticalCenter: parent.verticalCenter
                            width: root.coverSize
                            height: root.coverSize
                            source: CollectionData.faceSource(albumRow.face)
                            blurred: CollectionData.faceBlurred(albumRow.face)
                        }
                        Text {
                            id: name
                            x: box.indicator.width + box.spacing + root.coverSize + 8
                            width: parent.width - x
                            anchors.verticalCenter: parent.verticalCenter
                            text: box.text
                            font: box.font
                            color: Theme.text
                            elide: Text.ElideRight
                        }
                    }
                    onClicked: root.toggleAlbum(albumRow.modelData.id)
                }
                IconButton {
                    objectName: "pickerTarget"
                    Layout.rightMargin: 2
                    visible: !root.whole && root.viewId !== ""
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
