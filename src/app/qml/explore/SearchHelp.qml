import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// "Search help" panel of the search row (docs/features/search-field.md, "Search help"): example
// queries grouped as Tags and Filters, each with its meaning, then a closing note. `local` picks
// the place's list (Favorites and albums, or Explore; core/searchhelp.cpp); `ratingLocked` (safe
// workspace) hides the `rating:` example, which changes nothing there. A row is a button: click,
// Enter or Space emits `picked(example)` and closes the panel; F1 closes it too. Focus starts on
// the first row; Up and Down move between rows. The rows scroll when the window is too short for
// them (title and note stay put). On a narrow window it opens as a bottom sheet (Popover).
Popover {
    id: root

    property bool local: false
    property bool ratingLocked: false
    readonly property var entries: QuerySyntax.helpEntries(local).filter(
                                       e => !(ratingLocked && e.example.startsWith("rating:")))

    signal picked(string example)

    function pick(example) {
        root.closeExplicit();
        root.picked(example);
    }

    // Height the content may take: a sheet's cap, or on desktop the larger side of the anchor
    // (Popover flips above when below is short).
    readonly property real _room: (sheet ? oh * 0.85 - _keyboard
                                         : Math.max(oh - (ay + ah + gap) - edgeMargin,
                                                    ay - gap - edgeMargin))
                                  - topPadding - bottomPadding
    // The example column fits the widest example, so an inserted example is never elided.
    readonly property real _exampleWidth: {
        let w = 0;
        for (const e of entries)
            w = Math.max(w, exampleMetrics.advanceWidth(e.example));
        return Math.min(Math.ceil(w) + 1, 220);
    }

    readonly property real _ring: Theme.focusRingOffset + Theme.focusRingWidth

    function _row(i) {
        const d = rowRepeater.itemAt(i);
        return d ? d.row : null;
    }

    function _focusedIndex() {
        for (let i = 0; i < rowRepeater.count; ++i) {
            const r = _row(i);
            if (r && r.activeFocus)
                return i;
        }
        return -1;
    }

    function focusRow(i, reason) {
        const r = _row(i);
        if (r)
            r.forceActiveFocus(reason === undefined ? Qt.OtherFocusReason : reason);
    }

    // Scrolls the rows so `item` (a row's delegate: its group heading, if any, and the row) and
    // the row's focus ring are fully visible.
    function reveal(item) {
        const top = item.mapToItem(rows, 0, 0).y - _ring;
        const bottom = top + item.height + 2 * _ring;
        const maxY = Math.max(0, flick.contentHeight - flick.height);
        if (top < flick.contentY)
            flick.contentY = Math.max(0, top);
        else if (bottom > flick.contentY + flick.height)
            flick.contentY = Math.min(maxY, bottom - flick.height);
    }

    onOpened: {
        Layers.push(root, function () { root.closeExplicit(); });
        flick.contentY = 0;
        // A screen reader announces the first example instead of nothing.
        focusRow(0);
    }
    onClosed: Layers.remove(root)

    FontMetrics {
        id: exampleMetrics
        font.pixelSize: 14
        font.family: Theme.fontFamily
    }

    ColumnLayout {
        id: content
        width: 420
        spacing: 2
        focus: true

        Keys.onPressed: event => {
            if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                event.accepted = true;
                const n = rowRepeater.count;
                if (n === 0)
                    return;
                const i = root._focusedIndex();
                const next = i < 0 ? (event.key === Qt.Key_Down ? 0 : n - 1)
                                   : (i + (event.key === Qt.Key_Down ? 1 : -1) + n) % n;
                root.focusRow(next, Qt.TabFocusReason);
                return;
            }
            if (event.key !== Qt.Key_F1)
                return;
            event.accepted = true;
            const target = root.opener || root.anchor;
            root.closeExplicit();
            if (target && target.visible)
                target.forceActiveFocus(Qt.PopupFocusReason);
        }

        Text {
            id: title
            Layout.leftMargin: 4
            text: qsTr("Search help")
            color: Theme.text
            font.pixelSize: Theme.fontSize
            font.weight: Font.DemiBold
            font.family: Theme.fontFamily
            Accessible.role: Accessible.Heading
            Accessible.name: text
        }

        // The Flickable clips; it reaches `_ring` past the rows on the sides and below so a
        // row's focus ring is not cut off.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(0, Math.min(flick.contentHeight,
                                                         root._room - title.implicitHeight
                                                         - note.implicitHeight - note.Layout.topMargin
                                                         - 2 * content.spacing))

            Flickable {
                id: flick
                x: -root._ring
                width: parent.width + 2 * root._ring
                height: parent.height
                contentWidth: width
                contentHeight: rows.implicitHeight + root._ring
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                WheelScroller { flickable: flick }
                ScrollIndicator.vertical: ScrollIndicator {}

                ColumnLayout {
                    id: rows
                    x: root._ring
                    width: flick.width - 2 * root._ring
                    spacing: 2

                    Repeater {
                        id: rowRepeater
                        model: root.entries
                        delegate: ColumnLayout {
                            id: entry
                            required property var modelData
                            required property int index
                            readonly property bool startsGroup: index === 0
                                                                || root.entries[index - 1].group !== modelData.group
                            property alias row: row
                            Layout.fillWidth: true
                            spacing: 2

                            // Group heading, styled like SearchRow's PopoverTitle.
                            Text {
                                visible: entry.startsGroup
                                Layout.leftMargin: 4
                                Layout.topMargin: 6
                                text: entry.modelData.group
                                color: Theme.textMuted
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                                font.family: Theme.fontFamily
                                Accessible.role: Accessible.Heading
                                Accessible.name: text
                            }

                            Rectangle {
                                id: row
                                Layout.fillWidth: true
                                implicitHeight: Math.max(28, Theme.touchTarget,
                                                         Math.max(exampleText.implicitHeight,
                                                                  meaningText.implicitHeight) + 10)
                                radius: Theme.radiusMenuItem
                                color: rowArea.containsMouse || row.activeFocus ? Theme.popupHover : "transparent"
                                activeFocusOnTab: true
                                Accessible.role: Accessible.Button
                                Accessible.focusable: true
                                Accessible.name: entry.modelData.example + " " + entry.modelData.meaning
                                Accessible.onPressAction: root.pick(entry.modelData.example)
                                Keys.onReturnPressed: root.pick(entry.modelData.example)
                                Keys.onEnterPressed: root.pick(entry.modelData.example)
                                Keys.onSpacePressed: root.pick(entry.modelData.example)
                                onActiveFocusChanged: if (activeFocus) root.reveal(entry)

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    spacing: 12
                                    // In the search field's font, as it will read there.
                                    Text {
                                        id: exampleText
                                        Layout.preferredWidth: root._exampleWidth
                                        Layout.alignment: Qt.AlignVCenter
                                        text: entry.modelData.example
                                        elide: Text.ElideRight
                                        color: Theme.text
                                        font: exampleMetrics.font
                                    }
                                    Text {
                                        id: meaningText
                                        Layout.fillWidth: true
                                        Layout.alignment: Qt.AlignVCenter
                                        text: entry.modelData.meaning
                                        wrapMode: Text.Wrap
                                        color: Theme.textMuted
                                        font.pixelSize: Theme.fontSize
                                        font.family: Theme.fontFamily
                                    }
                                }
                                MouseArea {
                                    id: rowArea
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.pick(entry.modelData.example)
                                }
                                FocusRing { baseRadius: Theme.radiusMenuItem; shown: row.activeFocus }
                            }
                        }
                    }
                }
            }
        }

        Text {
            id: note
            Layout.fillWidth: true
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            Layout.topMargin: 6 - root._ring
            text: QuerySyntax.helpNote(root.local)
            wrapMode: Text.Wrap
            color: Theme.textMuted
            font.pixelSize: 12
            font.family: Theme.fontFamily
        }
    }
}
