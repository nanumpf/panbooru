import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// The blacklist editor (docs/features/tag-blacklist.md, "Editor"), one dialog for the global and
// the workspace list. Plain text, one tag or rating per line, colored like the search field,
// with the search field's autocomplete. Space starts a new line (a space on `#` lines); a paste
// is split into one term per line, with a note and Undo when a line held several terms. Ignored
// lines get a red wavy underline and their reason; tags Gelbooru doesn't know get "unknown tag".
// Saved as you type (BlacklistController, 600 ms); Done closes.
//
//   BlacklistEditorDialog { id: editor; controller: blacklist; workspaceName: Workspace.currentName }
//   editor.openList("global")   // or "workspace"
Popup {
    id: root

    property BlacklistController controller
    property string workspaceName
    /// "global" or "workspace".
    property string list: "global"
    property Item opener: null

    readonly property var categoryColors: ({
        artist: Theme.red, character: Theme.green, copyright: Theme.pink,
        metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99"
    })
    readonly property int lineGap: 10

    property bool loading: false
    property string lastText: ""       // ignores textChanged from formatting, not typing
    property bool savedFlash: false
    property string note: ""
    property var pasteUndo: null       // {pos, length, raw}: restores a split paste
    property var suggestions: []
    property int suggestIndex: 0
    property int suggestToken: -1
    property bool dismissed: true
    readonly property bool suggestOpen: area.activeFocus && !dismissed && suggestions.length > 0
    readonly property int caretLine: area.text.slice(0, area.cursorPosition).split("\n").length - 1

    function openList(which) {
        list = which;
        open();
    }

    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    padding: 26
    width: Math.min(560, (parent ? parent.width : 560) - 40)

    onAboutToShow: {
        loading = true;
        area.text = list === "global" ? controller.globalText : controller.workspaceText;
        highlighter.reset();
        area.cursorPosition = area.length;
        lastText = area.text;
        loading = false;
        note = "";
        pasteUndo = null;
        suggestions = [];
        dismissed = true;
        savedFlash = false;
        controller.checkTags(area.text);
    }
    onOpened: area.forceActiveFocus()
    onClosed: {
        controller.flush();
        suggestions = [];
        if (opener && opener.visible)
            opener.forceActiveFocus(Qt.OtherFocusReason);
    }

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.popoverMs }
            NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.popoverMs; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; to: 0; duration: Theme.popoverMs * 0.6 }
    }

    Overlay.modal: Rectangle { color: Theme.scrim }

    background: PopupSurface {
        radius: Theme.radiusDialog
        color: Theme.dialogBg
        border.color: Theme.dialogBorder
        shadowStrength: 0.6
    }

    Connections {
        target: root.visible ? root.controller : null
        function onSaved() {
            root.savedFlash = true;
            savedTimer.restart();
        }
    }
    Timer { id: savedTimer; interval: 1600; onTriggered: root.savedFlash = false }
    Timer {
        id: checkTimer
        interval: 600
        onTriggered: root.controller.checkTags(area.text)
    }
    Connections {
        target: SourceController
        function onSuggestionsReady(token, list) {
            if (token !== root.suggestToken)
                return;
            root.suggestions = list;
            root.suggestIndex = 0;
        }
    }

    // Applies `next` as the smallest replacement, so the edit stays on the field's undo stack.
    function applyEdit(next, cursor) {
        const old = area.text;
        let p = 0;
        while (p < old.length && p < next.length && old[p] === next[p])
            ++p;
        let s = 0;
        while (s < old.length - p && s < next.length - p
               && old[old.length - 1 - s] === next[next.length - 1 - s])
            ++s;
        if (old.length - s > p)
            area.remove(p, old.length - s);
        if (next.length - s > p)
            area.insert(p, next.slice(p, next.length - s));
        area.cursorPosition = cursor;
    }

    function removeSelection() {
        if (area.selectionStart !== area.selectionEnd)
            area.remove(area.selectionStart, area.selectionEnd);
    }

    function paste() {
        const raw = controller.clipboardText();
        if (raw === "")
            return;
        removeSelection();
        const r = controller.splitPaste(raw);
        const split = r.text.replace(/\n+$/, "");
        // Keep one term per line around the caret: the paste gets lines of its own.
        const pos = area.cursorPosition;
        const before = area.text.slice(0, pos);
        const after = area.text.slice(pos);
        const lead = before.length > 0 && !before.endsWith("\n") ? "\n" : "";
        const trail = after.length > 0 && !after.startsWith("\n") ? "\n" : "";
        const text = lead + split + trail;
        area.insert(pos, text);
        area.cursorPosition = pos + text.length;
        dismissed = true; // no autocomplete for pasted text
        suggestions = [];
        if (r.splitLines > 0) {
            note = qsTr("Split %1 lines into %2 tags").arg(r.splitLines).arg(r.splitTags);
            pasteUndo = { pos: pos, length: text.length, raw: lead + raw.replace(/\n+$/, "") + trail };
        } else {
            note = "";
            pasteUndo = null;
        }
    }

    function undoPaste() {
        if (!pasteUndo)
            return;
        const u = pasteUndo;
        area.remove(u.pos, u.pos + u.length);
        area.insert(u.pos, u.raw);
        area.cursorPosition = u.pos + u.raw.length;
        note = "";
        pasteUndo = null;
        area.forceActiveFocus();
    }

    function acceptSuggestion(suggestion) {
        if (!suggestion)
            return;
        const r = controller.acceptSuggestion(area.text, area.cursorPosition, suggestion.name);
        applyEdit(r.text, r.cursor);
        dismissed = true;
        suggestions = [];
        area.forceActiveFocus();
    }

    function suggest() {
        const term = controller.termAt(area.text, area.cursorPosition).replace(/^-/, "");
        if (term.length < 2 || term.indexOf("rating:") === 0) {
            suggestions = [];
            suggestToken = -1;
            return;
        }
        suggestToken = SourceController.suggest(term);
    }

    // Per-line marks drawn over the field: ignored lines and unknown tags.
    readonly property var marks: {
        const info = controller ? controller.tagInfo : ({});
        const lines = controller ? controller.parseLines(area.text) : [];
        const out = [];
        let start = 0;
        const texts = area.text.split("\n");
        for (let i = 0; i < lines.length; ++i) {
            const l = lines[i];
            const raw = texts[i] || "";
            const lead = raw.length - raw.replace(/^\s+/, "").length;
            const termEnd = raw.replace(/\s+$/, "").length;
            let kind = "";
            let message = "";
            if (l.kind === "error") {
                kind = "error";
                message = l.message;
            } else if (l.kind === "tag" && i !== caretLine && info[l.term] && info[l.term].unknown) {
                kind = "unknown";
                message = qsTr("unknown tag");
            }
            if (kind !== "")
                out.push({ line: i, kind: kind, message: message,
                           from: start + lead, to: start + termEnd });
            start += raw.length + 1;
        }
        return out;
    }

    contentItem: FocusScope {
        implicitHeight: column.implicitHeight
        Keys.onEscapePressed: event => {
            event.accepted = true;
            if (root.suggestOpen)
                root.dismissed = true;
            else
                root.close();
        }

        ColumnLayout {
            id: column
            anchors.fill: parent
            spacing: 6

            RowLayout {
                Layout.fillWidth: true
                Text {
                    Layout.fillWidth: true
                    text: root.list === "global" ? qsTr("Global blacklist")
                                                 : qsTr("Blacklist for %1").arg(root.workspaceName)
                    color: "#e4e8f0"
                    font.pixelSize: 19
                    font.weight: Font.Medium
                    font.family: Theme.fontFamily
                    elide: Text.ElideRight
                    Accessible.role: Accessible.Heading
                }
                Text {
                    text: qsTr("Saved")
                    color: Theme.green
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                    opacity: root.savedFlash ? 1 : 0
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                }
            }
            Text {
                Layout.fillWidth: true
                Layout.bottomMargin: 10
                wrapMode: Text.Wrap
                text: (root.list === "global" ? qsTr("Applies to all workspaces.")
                                              : qsTr("Applies only to %1.").arg(root.workspaceName))
                      + " " + qsTr("One tag or rating per line; # starts a comment.")
                color: Theme.textMuted
                font.pixelSize: Theme.fontSize
                font.family: Theme.fontFamily
            }

            Rectangle {
                id: field
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(26 * 4 + 20, Math.min(area.contentHeight + 20, 26 * 14 + 20))
                radius: Theme.radiusField
                color: Theme.fieldBg
                border.width: 1
                border.color: area.activeFocus ? Theme.focus : Theme.fieldBorder

                Flickable {
                    id: flick
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    WheelScroller { flickable: flick }

                    TextArea.flickable: TextArea {
                        id: area
                        leftPadding: 13
                        rightPadding: 13
                        topPadding: 9    // the highlighter's gap sits above every line but the first
                        bottomPadding: 9
                        wrapMode: TextEdit.NoWrap
                        textFormat: TextEdit.PlainText
                        color: Theme.text
                        selectionColor: Theme.popupActive
                        selectedTextColor: Theme.text
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                        background: null
                        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                        Accessible.name: root.list === "global" ? qsTr("Global blacklist")
                                                                : qsTr("Blacklist for %1").arg(root.workspaceName)

                        BlacklistHighlighter {
                            id: highlighter
                            document: area.textDocument
                            tagInfo: root.controller ? root.controller.tagInfo : ({})
                            categoryColors: root.categoryColors
                            faintColor: Theme.textFaint
                            mutedColor: Theme.textMuted
                            lineGap: root.lineGap
                        }

                        onTextChanged: {
                            if (root.loading || text === root.lastText)
                                return;
                            root.lastText = text;
                            root.controller.edit(root.list, text);
                            checkTimer.restart();
                            if (root.pasteUndo && text.length === 0)
                                root.pasteUndo = null;
                            root.dismissed = false;
                            root.suggest();
                        }
                        onCursorPositionChanged: {
                            if (root.suggestions.length > 0
                                && root.controller.termAt(text, cursorPosition) === "")
                                root.dismissed = true;
                        }

                        Keys.onPressed: event => {
                            if (event.matches(StandardKey.Paste)) {
                                root.paste();
                                event.accepted = true;
                            } else if ((event.key === Qt.Key_Down || event.key === Qt.Key_Up) && root.suggestOpen) {
                                const delta = event.key === Qt.Key_Down ? 1 : -1;
                                root.suggestIndex = Math.max(0, Math.min(root.suggestions.length - 1, root.suggestIndex + delta));
                                event.accepted = true;
                            } else if ((event.key === Qt.Key_Tab || event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                       && root.suggestOpen) {
                                root.acceptSuggestion(root.suggestions[root.suggestIndex]);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Space && !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.AltModifier))) {
                                root.removeSelection();
                                const pos = area.cursorPosition;
                                const r = root.controller.typeSpace(area.text, pos);
                                if (r.text.length > area.text.length)
                                    area.insert(pos, r.text.charAt(pos));
                                area.cursorPosition = r.cursor;
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Tab) {
                                event.accepted = false; // leave the field
                            }
                        }

                        // Marks: wavy red underline for ignored lines, dotted for unknown tags,
                        // and the reason at the right end of the line.
                        Repeater {
                            model: root.marks
                            delegate: Item {
                                id: mark
                                required property var modelData
                                readonly property rect r0: { area.contentHeight; area.text; return area.positionToRectangle(modelData.from); }
                                readonly property rect r1: { area.contentHeight; area.text; return area.positionToRectangle(modelData.to); }
                                x: 0
                                y: r0.y
                                width: area.width
                                height: r0.height

                                Canvas {
                                    visible: mark.modelData.kind === "error"
                                    x: mark.r0.x
                                    y: parent.height - 1
                                    width: Math.max(4, mark.r1.x - mark.r0.x)
                                    height: 3
                                    onWidthChanged: requestPaint()
                                    onPaint: {
                                        const c = getContext("2d");
                                        c.clearRect(0, 0, width, height);
                                        c.strokeStyle = Theme.red;
                                        c.lineWidth = 1.2;
                                        c.beginPath();
                                        const p = 8;
                                        c.moveTo(0, height / 2);
                                        for (let x = 0; x < width; x += p) {
                                            c.quadraticCurveTo(x + p / 4, 0, x + p / 2, height / 2);
                                            c.quadraticCurveTo(x + 3 * p / 4, height, x + p, height / 2);
                                        }
                                        c.stroke();
                                    }
                                }
                                Row {
                                    visible: mark.modelData.kind !== "error"
                                    x: mark.r0.x
                                    y: parent.height - 1
                                    spacing: 2
                                    Repeater {
                                        model: Math.max(0, Math.floor((mark.r1.x - mark.r0.x) / 4))
                                        Rectangle { width: 2; height: 1; color: Theme.textMuted }
                                    }
                                }
                                Text {
                                    anchors.right: parent.right
                                    anchors.rightMargin: area.rightPadding + 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: mark.modelData.message
                                    color: mark.modelData.kind === "error" ? Theme.red : Theme.textFaint
                                    font.pixelSize: 11
                                    font.family: Theme.fontFamily
                                }
                            }
                        }
                    }
                }
            }

            RowLayout {
                visible: root.note !== ""
                Layout.fillWidth: true
                Layout.topMargin: 4
                spacing: 10
                Text {
                    Layout.fillWidth: true
                    text: root.note
                    color: Theme.textMuted
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                    Accessible.role: Accessible.AlertMessage
                }
                PbButton {
                    text: qsTr("Undo")
                    variant: "quiet"
                    enabled: root.pasteUndo !== null
                    onClicked: root.undoPaste()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 16
                Item { Layout.fillWidth: true }
                PbButton {
                    text: qsTr("Done")
                    variant: "primary"
                    onClicked: root.close()
                }
            }
        }
    }

    // ---- autocomplete (the search field's popover) ----
    Popup {
        id: suggestPopup
        parent: field
        readonly property rect caret: area.cursorRectangle
        x: area.leftPadding + 60
        y: caret.y - flick.contentY + caret.height + root.lineGap / 2 + 4
        width: 290
        padding: 6
        visible: root.suggestOpen
        focus: false
        closePolicy: Popup.NoAutoClose
        modal: false
        height: Math.min(suggestList.contentHeight, 340) + 12

        background: PopupSurface {}
        contentItem: ListView {
            id: suggestList
            WheelScroller { flickable: suggestList }
            clip: true
            model: root.suggestions
            currentIndex: root.suggestIndex
            boundsBehavior: Flickable.StopAtBounds
            onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
            delegate: Rectangle {
                id: sRow
                required property var modelData
                required property int index
                width: ListView.view.width
                height: 32
                radius: Theme.radiusMenuItem
                color: index === root.suggestIndex ? Theme.popupActive
                    : sArea.containsMouse ? Theme.popupHover : "transparent"
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 10
                    width: parent.width - 100
                    text: sRow.modelData.name
                    elide: Text.ElideRight
                    color: root.categoryColors[sRow.modelData.category] || Theme.blue
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    text: Number(sRow.modelData.count).toLocaleString(Qt.locale("en_US"), "f", 0)
                    color: Theme.textFaint
                    font.pixelSize: 11
                    font.family: Theme.fontFamily
                }
                MouseArea {
                    id: sArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.acceptSuggestion(sRow.modelData)
                }
            }
        }
        onVisibleChanged: if (visible) Layers.push(suggestPopup, function () { root.dismissed = true; })
                          else Layers.remove(suggestPopup)
    }
}
