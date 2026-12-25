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
// Escape closes the open section, then the list, and gives the focus back to the query. One row is
// highlighted: the keyboard's after a key press, the one under the pointer after the mouse moved.
//
// In a low window the rows scroll above the Search button.
Popover {
    id: root

    required property Item row
    property string openSection: ""      // "", "posted" or "booru"
    /// The list closed after a search: of the staged draft, or for the booru picked.
    signal searched()

    /// What opens now is there at once: the list is closed, or only just opening.
    property bool instant: true

    /// The keyboard was used last, not the mouse.
    property bool keyboard: false

    function keyUsed() {
        keyboard = true;
    }

    /// Opens the list at `anchor` with a section open, or opens the section when the list is open
    /// already. A section that is open and has the focus keeps it.
    function openWith(anchor, section) {
        if (!opened) {
            openFor(anchor);
            keyboard = true;   // show where the focus went
        }
        const target = row.filterKeys.indexOf(section) >= 0 ? rowFor(section) : null;
        if (target && (openSection !== section
                       || _childWith(rows, content.Window.activeFocusItem) !== target))
            target.takeFocus();
        openSection = target ? section : "";
    }

    function rowFor(key) {
        return Array.from(rows.children).find(item => item.key === key) || null;
    }

    /// The child of `container` that `item` is or is in, or null.
    function _childWith(container, item) {
        while (item && item.parent !== container)
            item = item.parent;
        return item || null;
    }

    /// The choice of a strip that stands in for its row's name.
    function _choiceName(strip) {
        const choice = keyboard ? strip.focusedChoice : strip.hoveredChoice;
        return choice ? choice.modelData : "";
    }

    function _toggleSection(key) {
        openSection = openSection === key ? "" : key;
    }

    function _closeSection() {
        const target = rowFor(openSection);
        openSection = "";
        target.takeFocus();
    }

    function _step(dir) {
        const stops = Array.from(rows.children).concat([searchSlot])
            .filter(item => item.enabled && item.takeFocus);
        const focused = content.Window.activeFocusItem;
        const at = stops.indexOf(_childWith(rows, focused) || _childWith(content, focused));
        const next = at < 0 ? (dir > 0 ? 0 : stops.length - 1) : (at + dir + stops.length) % stops.length;
        stops[next].takeFocus();
    }

    property Item _lastFocus: null

    /// Tab went to `item` in the closing section of `row`: on to what comes after it, or back to the
    /// row's header.
    function _passSection(row, item) {
        let next = null;
        if (_childWith(rows, _lastFocus) === row) {
            next = item.nextItemInFocusChain(true);
            // Where Tab only goes to text fields (a macOS setting) there may be no others.
            while (next && next !== item && row.isLeaving(next))
                next = next.nextItemInFocusChain(true);
        }
        if (next && next !== item)
            next.forceActiveFocus(Qt.TabFocusReason);
        else
            row.takeFocus();
    }

    // Told when closed: closing gives the focus back to where it was. The Search button stays till
    // then.
    property bool _searching: false
    // A booru was picked, which searches too, but is no reason for the Search button to show.
    property bool _booruPicked: false

    function _search() {
        _searching = true;
        row.submit();
        _afterSearch();
    }

    /// From after To searches nothing: the list then stays, with Posted open.
    function _afterSearch() {
        if (row.showDates && row.datesInverted) {
            _searching = false;
            return;
        }
        _searching = true;
        closeExplicit();
    }

    objectName: "filterList"
    padding: 6
    lively: true
    opener: row.inputItem
    // Its right edge on the search pill's, which ends where the row does. Added up, so that it
    // follows the row (mapToItem does not).
    readonly property real rowRight: {
        let right = row.width;
        for (let item = row; item; item = item.parent)
            right += item.x;
        return right;
    }
    x: Math.max(edgeMargin, Math.min(rowRight, ow - edgeMargin) - width)

    function _settled() {
        instant = !visible;
    }

    onAboutToShow: {
        _searching = false;
        _booruPicked = false;
        Qt.callLater(_settled);
        keyboard = false;
        content.pointer = null;
        scroll.contentY = 0;
        content.focus = true;   // no current row yet
    }
    onOpened: Layers.push(root, function () { root.closeExplicit(); })
    onClosed: {
        Layers.remove(root);
        instant = true;
        openSection = "";
        if (_searching || _booruPicked) {
            _searching = false;
            _booruPicked = false;
            searched();
        }
    }
    onOpenSectionChanged: {
        if (openSection === "posted")
            row.today = MediaLogic.today();
        if (openSection !== "")
            scroll.reveal(rowFor(openSection));
    }

    Connections {
        target: root.row
        function onFilterKeysChanged() {
            if (root.row.filterKeys.indexOf(root.openSection) < 0)
                root.openSection = "";
        }
    }

    Connections {
        target: content.Window.window
        function onActiveFocusItemChanged() {
            const item = content.Window.activeFocusItem;
            const row = root._childWith(rows, item);
            if (root.opened && row && row.isLeaving(item)) {
                root._passSection(row, item);
                return;
            }
            root._lastFocus = item;
            // What had the focus went (a row, a section, the Search button): the keys still work.
            if (root.opened && item === root.contentItem)
                content.forceActiveFocus();
            else if (row)
                scroll.reveal(item.currentItem ? item.currentItem() : item);
        }
    }

    Item {
        id: content
        objectName: "filterListContent"
        // 292, or what the longest order's name needs next to the order icons in a wider system
        // font (Linux): the rest is the row's icon, margins and pin (FilterListRow).
        width: Math.max(292, 37 + orderNameWidth + 2 + orderChoices.width + 39)
        readonly property real orderNameWidth: {
            let widest = 0;
            for (const sort of root.row.sorts)
                widest = Math.max(widest, nameFont.advanceWidth(root.row.orderName(sort)));
            return Math.ceil(widest);
        }
        FontMetrics { id: nameFont; font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
        height: scroll.height + searchSlot.height

        // Only a pointer that moved inside the panel counts: rows also move under one that rests,
        // and the panel can grow over it.
        property var pointer: null
        HoverHandler {
            onHoveredChanged: if (!hovered) content.pointer = null
            onPointChanged: {
                if (!hovered)
                    return;
                const p = point.scenePosition;
                const last = content.pointer;
                if (last && (p.x !== last.x || p.y !== last.y))
                    root.keyboard = false;
                content.pointer = Qt.point(p.x, p.y);
            }
        }

        Keys.onPressed: event => {
            root.keyUsed();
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

        RevealFlickable {
            id: scroll
            objectName: "filterListScroll"
            width: parent.width
            height: Math.min(contentHeight, root.oh - 2 * root.edgeMargin - 2 * root.padding
                                            - searchSlot.height)
            contentHeight: rows.height

            Column {
                id: rows
                width: parent.width
                // With the panel's padding: 16 px from the panel's edge to the first and last row's
                // icons, as at the sides. The Search button is as far from the bottom as from the
                // sides.
                topPadding: 1.5
                bottomPadding: 1.5 * (1 - searchSlot.reveal)

                FilterListRow {
                    width: parent.width
                    key: "rating"
                    row: root.row
                    list: root
                    icon: "rating"
                    name: root.row.filterName(key)
                    hoverName: root._choiceName(ratingDots)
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
                    list: root
                    icon: "image"
                    name: root.row.filterName(key)
                    hoverName: root.row.mediaName(root._choiceName(mediaToggles))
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
                    list: root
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
                    list: root
                    icon: "sort"
                    name: root.row.filterName(key)
                    hoverName: root.row.orderName(root._choiceName(orderChoices))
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
                    list: root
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
                    list: root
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
            }
        }

        Item {
            id: searchSlot
            readonly property real reveal: searchSlide.value
            Spread {
                id: searchSlide
                on: root.row.dirty || root._searching
                instant: root.instant
            }
            function takeFocus() {
                searchButton.forceActiveFocus(Qt.OtherFocusReason);
            }
            y: scroll.height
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
                color: searchArea.containsMouse && !root.keyboard ? Qt.lighter(root.row.pendingFill, 1.12) : root.row.pendingFill
                activeFocusOnTab: true
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Search")
                Accessible.onPressAction: root._search()
                Keys.onPressed: event => {
                    root.keyUsed();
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
        PostedEditor {
            row: root.row
            showTitle: false
            showSearch: false
            clearInSummary: true
            onSubmitted: root._afterSearch()
            hoverShown: !root.keyboard
            onKeyUsed: root.keyUsed()
        }
    }
    Component {
        id: booruSection
        BooruList {
            readonly property bool shown: root.openSection === "booru"
            onShownChanged: if (shown) resetCurrent()
            Component.onCompleted: resetCurrent()
            highlightedIndex: !root.keyboard ? hoveredIndex : activeFocus ? currentIndex : -2
            hoverSelects: !root.keyboard
            onKeyUsed: root.keyUsed()
            onCurrentIndexChanged: if (activeFocus && root.keyboard) scroll.reveal(currentItem())
            activeFocusOnTab: true
            boorus: root.row.boorus
            showSwitch: root.row.showBooruChoice
            current: root.row.booru
            multi: root.row.multi
            leftOut: root.row.leftOut
            states: root.row.booruStates
            onPicked: id => {
                const other = id !== root.row.booru;
                root._booruPicked = other;
                root.closeExplicit();
                if (other)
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
