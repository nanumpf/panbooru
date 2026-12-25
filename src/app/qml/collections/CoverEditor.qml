import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Cover editor (UI Decisions section 9, Album-Fan spec): primary large at the top, three
// supporting images in a centered row, a tag-searchable candidate grid below. Drag a supporting
// image to reorder (swaps slots), drop anything on the primary to swap/replace it, or click a
// candidate to place it in the first free slot. Everything is provisional until Save; Cancel and
// Escape discard, outside clicks do nothing. Blacklisted posts are drawn blurred, as on the cover.
//
//   editor.openWith(slots, candidates)   // slots: 4 picks or null, picks: {itemId, src, available, blacklisted, tags[]}
//   onSaveRequested: ids => ...          // ids: 4 item ids or null; call editor.finish(errorText)
PbDialog {
    id: root

    property var candidates: []
    property string searchPlaceholder: qsTr("Find album images by tag…")
    property bool saving: false
    property string error: ""
    property var draft: [null, null, null, null]
    property string query: ""
    property int overSlot: -1

    readonly property var slotIds: draft.map(s => s ? s.itemId : null)
    readonly property bool canSave: {
        if (saving)
            return false;
        const ids = slotIds.filter(id => id !== null);
        if (ids.length === 0)
            return false;
        return ids.every((id, i) => ids.indexOf(id) === i);
    }
    readonly property var visibleCandidates: {
        const needle = query.trim().toLowerCase();
        if (!needle)
            return candidates;
        return candidates.filter(c => (c.tags || []).some(t => t.toLowerCase().indexOf(needle) >= 0));
    }

    signal saveRequested(var ids)

    title: qsTr("Edit cover")
    dialogWidth: 480
    manualConfirm: true
    confirmText: saving ? qsTr("Saving…") : qsTr("Save")
    confirmEnabled: canSave
    onConfirmRequested: saveRequested(slotIds)
    initialFocus: searchField

    function openWith(slots, cands) {
        candidates = cands || [];
        draft = [0, 1, 2, 3].map(i => slots && slots[i] ? Object.assign({}, slots[i]) : null);
        query = "";
        error = "";
        saving = false;
        searchField.text = "";
        open();
    }

    // Call when the save request ended; closes on success, shows the message otherwise.
    function finish(errorText) {
        saving = false;
        if (errorText)
            error = errorText;
        else
            accept();
    }

    function beginSave() {
        error = "";
        saving = true;
    }

    // ---- drag bookkeeping ----
    property var dragPick: null
    property int dragFrom: -1
    property real dragX: 0
    property real dragY: 0

    function slotItemAt(index) { return index === 0 ? mainSlot : supportRow.itemAt(index - 1); }

    function slotAtScene(x, y) {
        for (let i = 0; i < 4; ++i) {
            const it = slotItemAt(i);
            if (!it)
                continue;
            const p = it.mapFromItem(null, x, y);
            if (p.x >= -4 && p.y >= -4 && p.x <= it.width + 4 && p.y <= it.height + 4)
                return i;
        }
        return -1;
    }

    function dragStart(pick, from) { dragPick = pick; dragFrom = from; }
    function dragMove(x, y) { dragX = x; dragY = y; overSlot = slotAtScene(x, y); }
    function dragEnd(x, y) {
        const to = slotAtScene(x, y);
        const pick = dragPick, from0 = dragFrom;
        dragPick = null; dragFrom = -1; overSlot = -1;
        if (!pick || to < 0)
            return;
        const from = from0 >= 0 ? from0 : draft.findIndex(s => s && s.itemId === pick.itemId);
        if (from === to)
            return;
        const next = draft.slice();
        if (from >= 0) {
            const moved = next[from];
            next[from] = next[to];
            next[to] = moved;
        } else {
            next[to] = pick;
        }
        draft = next;
    }

    function place(pick) {
        if (draft.some(s => s && s.itemId === pick.itemId))
            return;
        const next = draft.slice();
        const empty = next.findIndex(s => s === null);
        next[empty >= 0 ? empty : 3] = pick;
        draft = next;
    }

    function labelFor(pick) {
        const t = (pick.tags || []).slice(0, 3).join(", ");
        return t || qsTr("Cover image");
    }

    // The picture of a pick.
    component Face: Item {
        id: faceItem
        property var pick: null
        property real radius: 0   // of the blurred one
        property alias sourceSize: sharp.sourceSize
        property alias asynchronous: sharp.asynchronous
        readonly property string url: CollectionData.faceSource(pick)
        readonly property bool blurred: CollectionData.faceBlurred(pick) && url !== ""
        anchors.fill: parent
        Image {
            id: sharp
            anchors.fill: parent
            visible: faceItem.url !== "" && !faceItem.blurred
            source: faceItem.blurred ? "" : faceItem.url
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
        }
        Loader {
            anchors.fill: parent
            active: faceItem.blurred
            sourceComponent: BlurredCover { radius: faceItem.radius; source: faceItem.url }
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 0

        Rectangle {
            id: mainSlot
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 170
            Layout.preferredHeight: 185
            radius: 12
            color: "#191e27"
            clip: true
            border.width: root.overSlot === 0 ? 2 : 0
            border.color: "#a9c8ee"
            Accessible.name: qsTr("Primary cover")
            Face {
                pick: root.draft[0]
                radius: mainSlot.radius
                sourceSize: Qt.size(340, 370)
            }
            Icon {
                anchors.centerIn: parent
                visible: !root.draft[0]
                name: "image"
                size: 38
                color: "#535e73"
            }
            // The primary can be dragged out too (to swap with a supporting image).
            DragHandler {
                enabled: root.draft[0] !== null
                target: null
                onActiveChanged: {
                    if (active) root.dragStart(root.draft[0], 0);
                    else root.dragEnd(centroid.scenePosition.x, centroid.scenePosition.y);
                }
                onCentroidChanged: if (active) root.dragMove(centroid.scenePosition.x, centroid.scenePosition.y)
            }
        }

        Row {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 20
            spacing: 10
            Repeater {
                id: supportRow
                model: 3
                delegate: Rectangle {
                    id: slot
                    required property int index
                    readonly property int slotIndex: index + 1
                    readonly property var pick: root.draft[slotIndex]
                    width: 76
                    height: 84
                    radius: 8
                    color: "#191e27"
                    clip: true
                    border.width: root.overSlot === slotIndex ? 2 : 0
                    border.color: "#afc8f2"
                    Accessible.name: pick ? qsTr("Supporting image %1").arg(slotIndex)
                                          : qsTr("Empty supporting image %1").arg(slotIndex)
                    Face {
                        pick: slot.pick
                        radius: slot.radius
                        sourceSize: Qt.size(152, 168)
                    }
                    Icon {
                        anchors.centerIn: parent
                        visible: slot.pick === null
                        name: "image"
                        size: 20
                        color: "#535e73"
                    }
                    DragHandler {
                        enabled: slot.pick !== null
                        target: null
                        cursorShape: Qt.OpenHandCursor
                        onActiveChanged: {
                            if (active) root.dragStart(slot.pick, slot.slotIndex);
                            else root.dragEnd(centroid.scenePosition.x, centroid.scenePosition.y);
                        }
                        onCentroidChanged: if (active) root.dragMove(centroid.scenePosition.x, centroid.scenePosition.y)
                    }
                }
            }
        }

        PbTextField {
            id: searchField
            Layout.fillWidth: true
            Layout.topMargin: 20
            placeholderText: root.searchPlaceholder
            leadingIcon: "search"
            Accessible.name: qsTr("Find cover images by tag")
            onTextChanged: root.query = text
        }

        Flickable {
            id: candFlick
            Layout.fillWidth: true
            Layout.topMargin: 12
            Layout.preferredHeight: 130
            contentWidth: width
            contentHeight: candGrid.height
            clip: true
            interactive: Shell.compact   // by finger; a tap places an image there
            boundsBehavior: Flickable.StopAtBounds

            WheelHandler {
                onWheel: event => {
                    candFlick.contentY = Math.max(0, Math.min(candFlick.contentHeight - candFlick.height,
                        candFlick.contentY - event.angleDelta.y / 2));
                }
            }

            Grid {
                id: candGrid
                width: parent.width
                columns: 5
                spacing: 6
                readonly property real cell: (width - spacing * 4) / 5
                Repeater {
                    model: root.visibleCandidates
                    delegate: Rectangle {
                        id: cand
                        required property var modelData
                        width: candGrid.cell
                        height: 65
                        radius: 5
                        color: "#191e27"
                        clip: true
                        Accessible.name: root.labelFor(modelData)
                        Face {
                            pick: cand.modelData
                            radius: cand.radius
                            sourceSize: Qt.size(120, 130)
                        }
                        Rectangle {
                            anchors.fill: parent
                            color: "transparent"
                            radius: 5
                            border.width: root.draft.some(s => s && s.itemId === cand.modelData.itemId) ? 2 : 0
                            border.color: Theme.focus
                        }
                        TapHandler { onTapped: root.place(cand.modelData) }
                        DragHandler {
                            enabled: !Shell.compact
                            target: null
                            cursorShape: Qt.OpenHandCursor
                            onActiveChanged: {
                                if (active) root.dragStart(cand.modelData, -1);
                                else root.dragEnd(centroid.scenePosition.x, centroid.scenePosition.y);
                            }
                            onCentroidChanged: if (active) root.dragMove(centroid.scenePosition.x, centroid.scenePosition.y)
                        }
                    }
                }
            }
        }

        Text {
            textFormat: Text.PlainText
            visible: root.visibleCandidates.length === 0
            Layout.fillWidth: true
            Layout.topMargin: 8
            text: root.candidates.length === 0 ? qsTr("No images to choose from yet.") : qsTr("No matching images.")
            color: Theme.textFaint
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }

        Text {
            textFormat: Text.PlainText
            visible: root.error.length > 0
            Layout.fillWidth: true
            Layout.topMargin: 12
            text: root.error
            color: Theme.danger
            wrapMode: Text.Wrap
            font.pixelSize: Theme.fontSize
            font.family: Theme.fontFamily
            Accessible.role: Accessible.AlertMessage
        }
    }

    // Drag ghost, above everything.
    Item {
        id: ghost
        parent: Overlay.overlay
        visible: root.dragPick !== null
        z: 10000
        width: 64
        height: 64
        x: root.dragX - width / 2
        y: root.dragY - height / 2
        opacity: 0.85
        Rectangle {
            anchors.fill: parent
            radius: 8
            color: "#191e27"
            clip: true
            Face {
                pick: root.dragPick
                radius: 8
                sourceSize: Qt.size(128, 128)
                asynchronous: false
            }
        }
    }
}
