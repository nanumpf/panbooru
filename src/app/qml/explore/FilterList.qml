import QtQuick
import QtQuick.Layouts
import Panbooru

// The filter list under the filter button: a row per filter the page has (FilterListRow), with its
// control in the row. Posted and Booru open in place, one at a time (`openSection`). While the
// draft differs from the applied search, a Search button stands at the bottom.
//
// Rating, Media and Posted are staged in `row`, the SearchRow, and stay staged when the list
// closes. Order, Booru and Blacklist apply at once, and the list stays open and keeps the keyboard
// focus, except when a single booru is picked.
//
// Up and Down go through the rows, Left and Right through a row's choices (see FilterListRow).
// Escape closes the open section, then the list, and gives the focus back to the query.
Popover {
    id: root

    required property Item row
    property string openSection: ""      // "", "posted" or "booru"
    /// The list closed after searching the staged draft.
    signal searched()

    /// Opens the list at `anchor` with a section open, or opens the section when it is open already.
    function openWith(anchor, section) {
        if (!opened)
            openFor(anchor);
        openSection = row.filterKeys.indexOf(section) >= 0 ? section : "";
        const target = rowFor(openSection);
        if (target)
            target.takeFocus(Qt.MouseFocusReason);
    }

    function rowFor(key) {
        return Array.from(content.children).find(item => item.key === key) || null;
    }

    function _toggleSection(key) {
        openSection = openSection === key ? "" : key;
    }

    function _closeSection() {
        const target = rowFor(openSection);
        openSection = "";
        target.takeFocus(Qt.TabFocusReason);
    }

    function _step(dir) {
        const stops = Array.from(content.children).filter(item => item.enabled && item.takeFocus);
        let current = content.Window.activeFocusItem;
        while (current && current.parent !== content)
            current = current.parent;
        const at = stops.indexOf(current);
        const next = at < 0 ? (dir > 0 ? 0 : stops.length - 1) : (at + dir + stops.length) % stops.length;
        stops[next].takeFocus(Qt.TabFocusReason);
    }

    // Told when closed: closing gives the focus back to where it was.
    property bool _searching: false

    function _search() {
        row.submit();
        _afterSearch();
    }

    /// From after To searches nothing: the list then stays, with Posted open.
    function _afterSearch() {
        if (row.showDates && row.datesInverted)
            return;
        _searching = true;
        closeExplicit();
    }

    objectName: "filterList"
    padding: 6
    opener: row.inputItem
    // Its right edge on the search pill's, which ends where the row does.
    property real rowRight: 0
    x: Math.max(edgeMargin, rowRight - width)

    onAboutToShow: {
        _searching = false;
        rowRight = row.mapToItem(parent, row.width, 0).x;
        content.focus = true;   // no current row yet
    }
    onOpened: Layers.push(root, function () { root.closeExplicit(); })
    onClosed: {
        Layers.remove(root);
        openSection = "";
        if (_searching)
            searched();
    }
    onOpenSectionChanged: if (openSection === "posted") row.today = MediaLogic.today()

    Connections {
        target: root.row
        function onFilterKeysChanged() {
            if (root.row.filterKeys.indexOf(root.openSection) < 0)
                root.openSection = "";
        }
    }

    // What had the focus went (a row, a section, the Search button): the keys still work.
    Connections {
        target: content.Window.window
        function onActiveFocusItemChanged() {
            if (root.opened && content.Window.activeFocusItem === root.contentItem)
                content.forceActiveFocus();
        }
    }

    Column {
        id: content
        objectName: "filterListContent"
        width: 292
        // With the panel's padding: 16 px from the panel's edge to the first and last row's icons,
        // as at the sides. The Search button is as far from the bottom as from the sides.
        topPadding: 1.5
        bottomPadding: 1.5 * (1 - searchSlot.reveal)

        Keys.onPressed: event => {
            switch (event.key) {
            case Qt.Key_Down: root._step(1); break;
            case Qt.Key_Up: root._step(-1); break;
            case Qt.Key_Escape:
                if (root.openSection === "")
                    return;   // Popover closes the list
                root._closeSection();
                break;
            default: return;
            }
            event.accepted = true;
        }

        FilterListRow {
            width: parent.width
            key: "rating"
            row: root.row
            icon: "rating"
            name: root.row.filterName(key)
            hoverName: ratingDots.hoveredName
            strip: ratingDots
            RatingDots {
                id: ratingDots
                height: parent.height
                interactive: true
                dot: 16
                gap: 12
                selected: root.row.draftRating
                onToggled: choice => root.row.draftRating = root.row.toggleChoice(
                    root.row.ratingChoices, root.row.draftRating, choice)
            }
        }
        FilterListRow {
            width: parent.width
            key: "media"
            row: root.row
            icon: "image"
            name: root.row.filterName(key)
            hoverName: root.row.mediaName(mediaToggles.hoveredName)
            strip: mediaToggles
            controlMargin: 2   // the icons end where the dots do
            MediaToggles {
                id: mediaToggles
                height: parent.height
                interactive: true
                selected: root.row.draftMedia
                onToggled: choice => root.row.draftMedia = root.row.toggleChoice(
                    root.row.mediaChoices, root.row.draftMedia, choice)
            }
        }
        FilterListRow {
            id: postedRow
            width: parent.width
            key: "posted"
            row: root.row
            icon: "calendar"
            name: root.row.filterName(key)
            expandable: true
            open: root.openSection === key
            section: postedSection
            onActivated: root._toggleSection(key)
            ValueText {
                width: Math.min(implicitWidth, postedRow.controlMax)
                text: root.row.filterValue("posted")
            }
        }
        FilterListRow {
            width: parent.width
            key: "order"
            row: root.row
            icon: "sort"
            name: root.row.filterName(key)
            hoverName: root.row.orderName(orderChoices.hoveredName)
            strip: orderChoices
            controlMargin: 2   // the icons end where the dots do
            OrderChoices {
                id: orderChoices
                height: parent.height
                row: root.row
                sorts: root.row.sorts
                current: root.row.draftSort
                onPicked: sort => root.row.pickOrder(sort)
            }
        }
        FilterListRow {
            id: booruRow
            width: parent.width
            key: "booru"
            row: root.row
            icon: "layers"
            name: root.row.filterName(key)
            expandable: true
            open: root.openSection === key
            section: booruSection
            onActivated: root._toggleSection(key)
            Icon {
                visible: root.row.multi
                anchors.verticalCenter: parent.verticalCenter
                name: "layers"
                size: 16
                color: Theme.blue
            }
            BooruIcon {
                visible: !root.row.multi
                anchors.verticalCenter: parent.verticalCenter
                icon: root.row.booruEntry.icon || ""
                name: root.row.booruEntry.name || ""
            }
            ValueText {
                x: 22
                width: Math.min(implicitWidth, booruRow.controlMax - x)
                text: root.row.filterValue("booru")
            }
        }
        FilterListRow {
            width: parent.width
            key: "blacklist"
            row: root.row
            icon: root.row.blacklistState === "off" ? "eye-off" : "eye"
            name: root.row.filterName(key)
            clickable: true
            tooltip: root.row.blacklistTooltip
            onActivated: root.row.blacklistToggleRequested()
            PbSwitch {
                id: blacklistSwitch
                objectName: "blacklistSwitch"
                anchors.verticalCenter: parent.verticalCenter
                animated: false
                focusPolicy: Qt.NoFocus
                checked: root.row.blacklistState === "on"
                Accessible.ignored: true   // the row is the check box
                onToggled: {
                    checked = Qt.binding(() => root.row.blacklistState === "on");
                    root.row.blacklistToggleRequested();
                }
            }
        }

        Item {
            id: searchSlot
            readonly property real reveal: root.row.dirty ? 1 : 0
            function takeFocus(reason) {
                searchButton.forceActiveFocus(reason);
            }
            width: parent.width
            height: 40 * reveal
            visible: reveal > 0
            enabled: root.row.dirty
            clip: reveal < 1   // shown, the focus ring may stick out
            Rectangle {
                id: searchButton
                objectName: "listSearch"
                y: 6
                width: parent.width
                height: 34
                radius: 10
                color: searchArea.containsMouse ? Qt.lighter(root.row.pendingFill, 1.12) : root.row.pendingFill
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Search")
                Accessible.onPressAction: root._search()
                Keys.onPressed: event => {
                    if ([Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter].indexOf(event.key) < 0)
                        return;
                    event.accepted = true;
                    if (!event.isAutoRepeat)
                        root._search();
                }
                Text {
                    anchors.centerIn: parent
                    text: qsTr("Search")
                    color: "#ffffff"
                    font.pixelSize: Theme.fontSize
                    font.weight: Font.DemiBold
                    font.family: Theme.fontFamily
                }
                MouseArea {
                    id: searchArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root._search()
                }
                FocusRing { baseRadius: 10; shown: searchButton.activeFocus }
            }
        }
    }

    // ---- sections ----
    Component {
        id: postedSection
        ColumnLayout {
            spacing: 8
            PostedEditor {
                Layout.fillWidth: true
                row: root.row
                showTitle: false
                showSearch: false
                onSubmitted: root._afterSearch()
            }
            PbButton {
                objectName: "clearDates"
                visible: root.row.dateCount > 0
                text: qsTr("Clear dates")
                variant: "quiet"
                implicitHeight: 30
                onClicked: { root.row.draftFrom = ""; root.row.draftTo = ""; }
            }
        }
    }
    Component {
        id: booruSection
        BooruList {
            readonly property bool shown: root.openSection === "booru"
            onShownChanged: if (shown) resetCurrent()
            activeFocusOnTab: true
            boorus: root.row.boorus
            showSwitch: root.row.showBooruChoice
            current: root.row.booru
            multi: root.row.multi
            leftOut: root.row.leftOut
            states: root.row.booruStates
            onPicked: id => {
                root.closeExplicit();
                if (id !== root.row.booru)
                    root.row.booruPicked(id);
            }
            onMultiToggled: on => root.row.multiToggled(on)
            onLeftOutToggled: (id, leftOut) => root.row.leftOutToggled(id, leftOut)
            onRetried: id => root.row.booruRetried(id)
        }
    }

    // ---- small helpers ----
    component ValueText: Text {
        objectName: "filterRowValue"
        anchors.verticalCenter: parent ? parent.verticalCenter : undefined
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.textMuted
        font.pixelSize: Theme.fontSize
        font.family: Theme.fontFamily
    }
}
