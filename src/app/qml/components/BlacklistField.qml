import QtQuick
import QtQuick.Controls.Basic
import Panbooru

// One blacklist list edited in place (docs/features/tag-blacklist.md, "Settings > Blacklist").
// Plain text: tags and ratings separated by spaces or new lines, `#` starts a comment line.
// Colored like the search field, with the search field's autocomplete. Ignored terms get a red
// wavy underline and the line's reasons at its right end. No tag check (no alias or unknown-tag
// marks); Gelbooru is only asked for the tags' categories, for their colors. Saved as you type
// (BlacklistController, 600 ms) and at once when the field loses focus.
//
// The field grows with its text (no inner scrolling); `scrollTarget` is the page's Flickable,
// kept scrolled so the caret line stays visible.
//
//   BlacklistField { controller: blacklist; list: "global"; label: qsTr("Global blacklist");
//                    scrollTarget: flick }
Rectangle {
    id: root

    property BlacklistController controller
    /// "global" or "workspace".
    property string list: "global"
    property string label
    /// Drawn faded (the list does not apply here) but still editable.
    property bool dimmed: false
    property Flickable scrollTarget: null

    readonly property var categoryColors: ({
        artist: Theme.red, character: Theme.green, copyright: Theme.pink,
        metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99"
    })
    readonly property int lineGap: 10
    readonly property int minLines: 3

    property bool loading: false
    property string loadedWorkspace: "" // the workspace whose text the field shows
    property string lastText: ""       // ignores textChanged from loading, not typing
    property var suggestions: []
    property int suggestIndex: 0
    property int suggestToken: -1
    property int suggestStart: -1      // where the term the suggestions are for starts
    property bool scrolling: false     // keepCaretVisible is moving the page
    property bool dismissed: true
    readonly property bool suggestOpen: area.activeFocus && !dismissed && suggestions.length > 0

    implicitHeight: Math.max(area.implicitHeight, area.topPadding + area.bottomPadding
                             + minLines * area.font.pixelSize * 1.25 + (minLines - 1) * lineGap) + 2
    radius: Theme.radiusField
    color: Theme.fieldBg
    border.width: 1
    border.color: area.activeFocus ? Theme.focus : Theme.fieldBorder
    opacity: dimmed && !area.activeFocus ? 0.55 : 1
    Behavior on opacity { NumberAnimation { duration: 150 } }

    function storedText() {
        if (!controller) return "";
        return list === "global" ? controller.globalText : controller.workspaceText;
    }

    // Takes the stored text, unless the owner is typing here.
    // A different workspace's list always replaces the text, even mid-typing: an edit typed on
    // the old text would otherwise be saved into the new workspace.
    function load() {
        if (!controller || !controller.loaded)
            return;
        const switched = controller.workspaceId !== loadedWorkspace;
        if (area.activeFocus && !switched)
            return;
        loadedWorkspace = controller.workspaceId;
        const text = storedText();
        if (text === area.text)
            return;
        dismissed = true;
        suggestions = [];
        loading = true;
        area.text = text;
        highlighter.reset();
        lastText = text;
        loading = false;
        controller.lookupCategories(text);
    }

    Connections {
        target: root.controller
        function onListsChanged() { root.load(); }
    }
    Component.onCompleted: load()

    Timer {
        id: checkTimer
        interval: 600
        onTriggered: if (root.controller) root.controller.lookupCategories(area.text)
    }
    // The on-screen keyboard slides in after focus: keep the caret line above it.
    Connections {
        target: Shell
        function onKeyboardHeightChanged() { Qt.callLater(root.keepCaretVisible); }
    }
    // Scrolling the page by hand closes the suggestions, which would otherwise float over the
    // page header or past the window (the popup lives in the overlay, outside the page's clip).
    Connections {
        target: root.suggestOpen ? root.scrollTarget : null
        function onContentYChanged() {
            if (!root.scrolling)
                root.dismissed = true;
        }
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
        suggestStart = termStart(area.cursorPosition);
        suggestToken = SourceController.suggest(term);
    }

    // Start of the whitespace-free run touching `pos`.
    function termStart(pos) {
        const t = area.text;
        let i = pos;
        while (i > 0 && !/\s/.test(t[i - 1]))
            --i;
        return i;
    }

    // Scrolls the page so the caret line (and the suggestions under it) stay in view.
    function keepCaretVisible() {
        const f = scrollTarget;
        if (!f || !area.activeFocus)
            return;
        const r = area.cursorRectangle;
        const top = area.mapToItem(f.contentItem, r.x, r.y).y - 12;
        const bottom = top + r.height + 24 + (suggestOpen ? suggestPopup.height : 0);
        const visible = f.height - Shell.keyboardHeight;
        let y = f.contentY;
        if (bottom > y + visible)
            y = bottom - visible;
        if (top < y)
            y = top;
        const target = Math.max(0, Math.min(y, Math.max(0, f.contentHeight - f.height)));
        if (target === f.contentY)
            return;
        scrolling = true;
        f.contentY = target;
        scrolling = false;
    }

    // Ignored terms, and per line the distinct reasons joined.
    readonly property var parsed: controller ? controller.parseTerms(area.text) : []
    readonly property var errorTerms: parsed.filter(t => t.kind === "error")
    readonly property var lineReasons: {
        const byLine = {};
        const order = [];
        for (const t of errorTerms) {
            if (!(t.line in byLine)) {
                byLine[t.line] = { start: t.start, messages: [] };
                order.push(t.line);
            }
            if (byLine[t.line].messages.indexOf(t.message) < 0)
                byLine[t.line].messages.push(t.message);
        }
        return order.map(l => ({ start: byLine[l].start, message: byLine[l].messages.join(", ") }));
    }
    readonly property real reasonWidth: {
        let w = 0;
        for (const r of lineReasons)
            w = Math.max(w, reasonMetrics.advanceWidth(r.message));
        return Math.ceil(w);
    }
    FontMetrics {
        id: reasonMetrics
        font.pixelSize: 11
        font.family: Theme.fontFamily
    }

    TextArea {
        id: area
        anchors.fill: parent
        anchors.margins: 1
        leftPadding: 13
        // Room for the widest reason, so wrapped tags never run under it.
        rightPadding: 13 + (root.reasonWidth > 0 ? root.reasonWidth + 12 : 0)
        topPadding: 9    // the highlighter's gap sits above every line but the first
        bottomPadding: 9
        wrapMode: TextEdit.WrapAtWordBoundaryOrAnywhere
        textFormat: TextEdit.PlainText
        color: Theme.text
        selectionColor: Theme.popupActive
        selectedTextColor: Theme.text
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
        background: null
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
        Accessible.name: root.label

        BlacklistHighlighter {
            id: highlighter
            document: area.textDocument
            tagCategories: root.controller ? root.controller.tagCategories : ({})
            categoryColors: root.categoryColors
            faintColor: Theme.textFaint
            mutedColor: Theme.textMuted
            lineGap: root.lineGap
        }

        onTextChanged: {
            if (root.loading || text === root.lastText || !root.controller)
                return;
            root.lastText = text;
            root.controller.edit(root.list, text);
            checkTimer.restart();
            root.dismissed = false;
            root.suggest();
        }
        onCursorPositionChanged: {
            if (root.suggestions.length > 0 && root.controller
                && (root.controller.termAt(text, cursorPosition) === ""
                    || root.termStart(cursorPosition) !== root.suggestStart))
                root.dismissed = true;
        }
        onCursorRectangleChanged: Qt.callLater(root.keepCaretVisible)
        onActiveFocusChanged: {
            if (activeFocus) {
                Qt.callLater(root.keepCaretVisible);
                return;
            }
            root.dismissed = true;
            if (!root.controller)
                return; // the page is being torn down
            root.controller.flush();
            root.load(); // picks up a change made elsewhere while typing here
        }

        Keys.onPressed: event => {
            if (!root.suggestOpen) {
                if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                    // Leave the field (a TextEdit would type a tab).
                    const next = area.nextItemInFocusChain(event.key === Qt.Key_Tab);
                    if (next)
                        next.forceActiveFocus(Qt.TabFocusReason);
                    event.accepted = true;
                }
                return;
            }
            if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                const delta = event.key === Qt.Key_Down ? 1 : -1;
                root.suggestIndex = Math.max(0, Math.min(root.suggestions.length - 1, root.suggestIndex + delta));
                event.accepted = true;
            } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                root.acceptSuggestion(root.suggestions[root.suggestIndex]);
                event.accepted = true;
            } else if (event.key === Qt.Key_Escape) {
                root.dismissed = true;
                event.accepted = true;
            }
        }

        // Ignored terms: wavy red underline.
        Repeater {
            model: root.errorTerms
            delegate: Canvas {
                id: wave
                required property var modelData
                readonly property rect r0: { area.contentHeight; area.text; return area.positionToRectangle(modelData.start); }
                readonly property rect r1: { area.contentHeight; area.text; return area.positionToRectangle(modelData.end); }
                x: r0.x
                y: r0.y + r0.height - 1
                width: Math.max(4, r1.x - r0.x)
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
        }
        // The reasons, at the right end of their line.
        Repeater {
            model: root.lineReasons
            delegate: Text {
                textFormat: Text.PlainText
                required property var modelData
                readonly property rect r: { area.contentHeight; area.text; return area.positionToRectangle(modelData.start); }
                anchors.right: parent.right
                anchors.rightMargin: 13
                y: r.y + (r.height - height) / 2
                text: modelData.message
                color: Theme.red
                font.pixelSize: 11
                font.family: Theme.fontFamily
            }
        }
    }

    // ---- autocomplete (the search field's popover) ----
    Popup {
        id: suggestPopup
        parent: root
        readonly property rect caret: area.cursorRectangle
        x: Math.max(0, Math.min(caret.x, root.width - width))
        y: caret.y + caret.height + root.lineGap / 2 + 4
        width: Shell.compact ? Math.min(290, root.width) : 290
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
                height: Math.max(32, Theme.touchTarget)
                radius: Theme.radiusMenuItem
                color: index === root.suggestIndex ? Theme.popupActive
                    : sArea.containsMouse ? Theme.popupHover : "transparent"
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name
                Text {
                    textFormat: Text.PlainText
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
                    textFormat: Text.PlainText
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
        onVisibleChanged: {
            if (visible) {
                Layers.push(suggestPopup, function () { root.dismissed = true; });
                Qt.callLater(root.keepCaretVisible);
            } else {
                Layers.remove(suggestPopup);
            }
        }
    }
}
