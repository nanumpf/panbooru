import QtQuick
import QtQuick.Layouts
import Panbooru

// Which tag each booru of a Multi-Booru view uses for one tag of the query: the booru's icon, then
// its tag. The same name as typed is muted, another one stands out, a missing tag is a dash, and
// nothing is there before the booru answered. Without animation.
//
// The owner (SearchRow) opens it while the pointer rests on the tag and closes it when the pointer
// left both (`pointerInside`). It takes no keyboard focus and shields nothing behind it until a row
// is edited.
//
// A click on a row, the default booru's left out, turns its text into a field with the used tag.
// From then on (`editing`) the card keeps its rows and stays until Enter, Escape or a press
// outside, which like any popover's does nothing else. Enter on the text as it was only closes the
// card. Otherwise it emits `edited`, an empty `match` to remove the correction; the owner sets
// `saveToken` to what it calls this save and answers `saved(token, ok)`: true closes the card,
// false leaves the field as it is. The answer to another save changes nothing here.
Popover {
    id: root

    property string tag
    property var rows: []            // ExploreSearch.tagMatches[tag]
    property string defaultBooru     // its row can't be edited
    readonly property bool editing: editingBooru !== ""
    readonly property bool pointerInside: cardHover.hovered
    signal edited(string booru, string match)

    property string editingBooru: ""
    property bool saving: false
    property int saveToken: 0
    property string _openedWith: ""
    property var _shownRows: []

    function saved(token, ok) {
        if (!saving || token !== saveToken)
            return;
        saving = false;
        if (ok)
            closeExplicit();
    }

    function _save(match) {
        if (saving)
            return;
        if (match.trim() === _openedWith) {
            closeExplicit();
            return;
        }
        saving = true;
        edited(editingBooru, match.trim());
    }

    objectName: "tagMatchCard"
    // From an edit on until it opens again: still modal when the press that closes it is dealt with,
    // so that the press goes no further.
    modal: false
    onAboutToShow: modal = false
    focus: editing
    gap: 4
    enter: Transition {}
    exit: Transition {}

    // A feed's news must not rebuild the rows under the field.
    onRowsChanged: if (!editing) _shownRows = rows
    onEditingChanged: {
        if (editing) {
            modal = true;
            Layers.push(root, () => root.closeExplicit());
        } else {
            _shownRows = rows;
        }
    }
    onClosed: {
        editingBooru = "";
        saving = false;
    }

    HoverHandler {
        id: cardHover
        parent: root.contentItem.parent   // the whole card, its padding included
    }

    ColumnLayout {
        spacing: 0

        Repeater {
            model: root._shownRows
            delegate: Rectangle {
                id: row
                required property var modelData
                readonly property bool editable: modelData.booru !== root.defaultBooru
                readonly property bool editing: root.editingBooru === modelData.booru
                objectName: "tagMatchRow"
                Layout.fillWidth: true
                implicitWidth: Math.max(190, rowLayout.implicitWidth + 16)
                implicitHeight: Math.max(Theme.menuRowHeight, Theme.touchTarget)
                radius: Theme.radiusMenuItem
                color: editable && !editing && rowArea.containsMouse ? Theme.popupHover : "transparent"
                Accessible.role: editable ? Accessible.Button : Accessible.StaticText
                Accessible.name: modelData.used !== "" ? modelData.name + ": " + modelData.used
                                                       : modelData.name
                Accessible.onPressAction: row.edit()

                function edit() {
                    if (!editable || editing || root.saving)
                        return;
                    root.editingBooru = modelData.booru;
                    root._openedWith = modelData.used;
                    field.text = modelData.used;
                    field.forceActiveFocus(Qt.MouseFocusReason);
                    field.selectAll();
                }

                MouseArea {
                    id: rowArea
                    anchors.fill: parent
                    enabled: row.editable && !row.editing
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: row.edit()
                }

                RowLayout {
                    id: rowLayout
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    spacing: 9
                    BooruIcon {
                        icon: row.modelData.icon || ""
                        name: row.modelData.name
                    }
                    Text {
                        id: label
                        objectName: "tagMatchUsed"
                        visible: !row.editing
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        // Narrower than any window, so the card is never a bottom sheet.
                        Layout.maximumWidth: 260
                        text: row.modelData.state === "missing" ? "\u2013" : row.modelData.used
                        color: row.modelData.state === "translated" ? Theme.blue : Theme.textMuted
                        elide: Text.ElideRight
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                    PbTextField {
                        id: field
                        objectName: "tagMatchField"
                        visible: row.editing
                        Layout.fillWidth: true
                        Layout.preferredWidth: 220
                        implicitHeight: 26
                        leftPadding: 8
                        rightPadding: 8
                        readOnly: root.saving
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        Accessible.name: row.modelData.name
                        onAccepted: root._save(text)
                        Keys.onEscapePressed: root.closeExplicit()
                    }
                }
            }
        }
    }
}
