import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Gallery search row (docs/superpowers/specs/2026-12-22-search-bar-filters-design.md): one pill
// with the save-search button, the query, the post count, the boorus that failed, the pinned
// filters (BarItem; pins are Prefs.searchPins), the filter button with the number of changed
// filters that have no item, and the Search button, which fills while the draft differs from the
// applied search. While a multi-selection exists the selection pill replaces it.
//
// A click on an item opens its popover (Blacklist toggles at once). Rating, Media and Posted wait
// for Search; Order, Booru and Blacklist apply at once. The query keeps 120 px: a pill too narrow
// for everything drops the count first, then all items together. The filter button opens FilterList,
// which has every filter and the pins. The compact layout has no items; its filter button opens
// FiltersSheet, and Search shows only while there is something to apply.
//
// Collection pages (Favorites, albums) turn off the save-search button and the filters their
// local search cannot apply: `showSaveSearch`, `showRating`, `showMedia` (and `showDates`).
//
// Draft state lives here; the page owns what is applied. Call `reset(query, applied, dates)`
// when the view or its applied search changes. `search(query, filters)` carries
// {rating[], media[], sort, postedFrom?, postedTo?} (dates only when `showDates`).
//
// OR groups close themselves: typing `{` (before a space or the end) inserts `{ ~ }` with the
// caret in the first slot; Space or a picked suggestion moves to the second slot, then out of the
// group; Backspace in an untouched `{ ~ }` removes it. `{` over a selection wraps the selected
// words in one group (`cat dog` -> `{cat ~ dog}`). Empty slots are tidied away on Search.
//
// Autocomplete rules: Up/Down select, Tab or Enter on a selection inserts it plus a space, Tab
// with none selected inserts the first, Enter otherwise submits, Escape closes. Submitting, and
// Escape with nothing open, leave the field: it emits `focusReleased()` so the page takes focus
// back (single-key shortcuts work again on the results). The page feeds
// `suggestions` after `queryEdited(value, term)`; `term` is the tag at the caret up to the caret,
// without its `-`, `{` or `~` (OR groups), which a picked suggestion keeps. They close when the caret
// moves to another tag, until the next edit.
//
// The field colors the query (QueryHighlighter): tags by category, OR marks, meta-tags, and broken
// syntax underlined. Categories come from suggestions and from `categoryLookup(names, done)`,
// which the page sets: `done({name: category})`, or `done(null)` when the lookup failed, which is
// asked again with the next search or edit; they are kept per `booru`. `localSyntax` also flags what
// the local search cannot apply.
//
// Booru (Explore): `booru` is the view's, `boorus` the usable ones (BoorusController.usable),
// `defaultBooru` the default. The Booru item opens the booru menu and shows the layers icon, blue
// with `multi`, or the view's booru when that isn't the default. There is no booru filter while
// fewer than two boorus are usable, unless the view is on another booru than the default, or
// `multi` is on outside a safe workspace. The menu emits `booruPicked(id)`, `multiToggled(on)`,
// `leftOutToggled(id, leftOut)` and `booruRetried(id)`.
//
// `multi`, `leftOut` and `booruStates` (ExploreSearch.booruStates) are the view's. With `multi`
// each failed booru stands crossed out left of the items (a click opens the booru choice),
// suggestions and tag colors are the default booru's, and there is no "select all" (it would stand
// for the whole search).
//
// What points at a filter from outside the bar calls openFilterSection(key).
//
// An item that comes or goes with its pin, or with what the page has, slides. The page sets
// `viewKey`, the view it shows: another view's items and order icon are there at once.
//
// `tagMatches` (ExploreSearch.tagMatches): with `multi`, resting the pointer on one of its tags in
// the query opens TagMatchCard below it. A correction made there emits `tagMatchEdited(booru, name,
// match)`; the page names the save with `tagMatchSaving(token)` at once and answers it with
// `tagMatchSaved(token, ok)`.
Item {
    id: root

    readonly property var ratingChoices: ["General", "Sensitive", "Questionable", "Explicit"]
    readonly property var mediaChoices: ["Images", "Animated images", "Videos"]
    property var sorts: ["Newest", "Oldest", "Highest score", "Random"]
    property bool showDates: true
    property bool showSaveSearch: true
    property bool showMenuButton: true     // off on pages with a title, which has it at its left
    property bool showRating: true         // also absorbs typed `rating:x` tokens into the filter
    // A safe workspace shows only General posts and has no rating filter. `draftRating` keeps the
    // view's own filter; it is intersected by the backend, never rewritten here.
    property bool safeWorkspace: Workspace.safeMode
    readonly property bool safeLocked: showRating && safeWorkspace
    property bool showMedia: true
    property string viewKey: ""
    property string initialQuery: ""
    property var applied: ({ rating: [], media: [], sort: "Newest" })
    property var dates: ({ from: "", to: "" })
    property bool saved: false
    property string bookmarkLabel: qsTr("Save search")
    property var suggestions: []
    property var categoryLookup: null
    property bool localSyntax: false
    // Learned categories per booru: {booru: {name: category}}; "unknown" once looked up.
    property var categoryCache: ({})
    readonly property var tagCategories: categoryCache[tagBooru] || ({})
    property string booru: ""
    property bool multi: false
    property var leftOut: []
    property var booruStates: []
    property var tagMatches: ({})
    /// The booru suggestions and tag categories come from.
    readonly property string tagBooru: multi ? defaultBooru : booru
    property var boorus: []
    property string defaultBooru: ""
    /// {id, name, icon} of `booru`: from `boorus`, else BoorusController (switched off), else its id.
    readonly property var booruEntry: {
        for (const b of boorus || [])
            if (b.id === booru)
                return b;
        const known = booru !== "" ? (BoorusController.boorus, BoorusController.entry(booru)) : null;
        return known && known.id ? known : { id: booru, name: booru, icon: "" };
    }
    /// There are boorus to search together, or a way back is needed from a Multi-Booru view whose
    /// boorus went. Never in a safe workspace, which searches Gelbooru only.
    readonly property bool showBooruChoice: (boorus || []).length >= 2
                                            || (multi && !BoorusController.gelbooruOnly)
    readonly property bool showBooruChip: !multi && booru !== "" && booru !== defaultBooru
    property bool selecting: false
    property int selectedCount: 0
    property bool allQuery: false
    property bool removable: false
    property bool restrictedFocus: false
    // Tag blacklist (docs/features/tag-blacklist.md). blacklistState: "" (list empty, no filter),
    // "on" (the search was sent with blacklisted tags) or "off" (searched without the blacklist).
    // Its item emits blacklistToggleRequested. blacklistTooltip is the item's tooltip, StyledText
    // (Explore lists the tags left out and the ones skipped).
    /// Posts the applied search matches, -1 while unknown: a quiet "1,234 posts" after the query,
    /// "1,200/1,234 posts" when the blacklist hid some (Explore).
    property real resultTotal: -1
    readonly property string resultTotalLabel: {
        if (resultTotal < 0)
            return "";
        const n = v => Number(v).toLocaleString(Qt.locale("en_US"), "f", 0);
        if (blacklistState === "on" && blacklistHidden > 0)
            return qsTr("%1/%2 posts").arg(n(resultTotal)).arg(n(resultTotal + blacklistHidden));
        return resultTotal === 1 ? qsTr("1 post") : qsTr("%1 posts").arg(n(resultTotal));
    }
    property string blacklistState: ""
    property string blacklistTooltip: ""
    /// Posts the blacklist removed from the whole search, -1 while unknown (in resultTotalLabel).
    property int blacklistHidden: -1
    readonly property string blacklistLabel: blacklistState === "off" ? qsTr("Blacklist off")
                                                                      : qsTr("Blacklist on")
    readonly property bool menuOpen: ratingPop.visible || sortPop.visible || mediaPop.visible
                                     || datePop.visible || optionsPop.visible || booruPop.visible
                                     || ratingItemPop.visible || mediaItemPop.visible
                                     || orderItemPop.visible || postedItemPop.visible
                                     || filterList.visible || tagCard.editing
    readonly property bool fieldFocused: input.activeFocus
    readonly property bool dirty: draft.trim() !== initialQuery.trim()
        || draftRating.join("\0") !== appliedRating.join("\0")
        || draftMedia.join("\0") !== appliedMedia.join("\0")
        || draftSort !== appliedSort
        || (showDates && (draftFrom !== (dates.from || "") || draftTo !== (dates.to || "")))
    readonly property alias inputItem: input

    signal draftReset()                 // `reset` ran: text not in the draft yet goes too
    signal queryEdited(string value, string term)
    signal search(string query, var filters)
    /// The field gave up keyboard focus (search sent, or Escape with nothing open).
    signal focusReleased()
    signal bookmarkRequested()
    signal exitSelection()
    signal selectAllRequested()
    signal deselectRequested()
    signal albumRequested(Item anchor)
    signal favoriteRequested()
    signal downloadRequested()
    signal removeRequested()
    signal moreRequested(Item anchor)   // phone layout: the selection bar's ⋮
    signal datesStaged(string from, string to)
    signal blacklistToggleRequested()   // the Blacklist item clicked
    signal booruPicked(string id)       // another booru picked in the booru menu
    signal multiToggled(bool on)
    signal leftOutToggled(string id, bool leftOut)
    signal booruRetried(string id)
    signal tagMatchEdited(string booru, string name, string match)

    property string draft: ""
    property var draftRating: ratingChoices.slice()
    property var draftMedia: mediaChoices.slice()
    property string draftSort: "Newest"
    property string draftFrom: ""
    property string draftTo: ""
    property bool dismissed: false
    property int suggestIndex: -1
    /// The term of the last `queryEdited`, which the suggestions are for.
    property string suggestTerm: ""
    property string today: MediaLogic.today()

    readonly property var appliedRating: listed(ratingChoices, applied.rating)
    readonly property var appliedMedia: listed(mediaChoices, applied.media)
    readonly property string appliedSort: sorts.indexOf(applied.sort) >= 0 ? applied.sort : sorts[0]
    readonly property bool suggestOpen: input.activeFocus && !dismissed && suggestions.length > 0
                                        && !menuOpen
    readonly property int highlighted: suggestIndex < 0 ? -1 : Math.min(suggestIndex, suggestions.length - 1)
    readonly property int dateCount: (draftFrom ? 1 : 0) + (draftTo ? 1 : 0)
    readonly property bool datesInverted: MediaLogic.rangeInverted(draftFrom, draftTo)

    // ---- filters: which the page has, which are pinned to the search pill, which are changed ----

    /// Every filter, in the fixed order.
    readonly property var allFilterKeys: ["rating", "media", "posted", "order", "booru", "blacklist"]
    /// The filters this page has, in the fixed order.
    readonly property var filterKeys: {
        const keys = [];
        if (showRating && !safeWorkspace)
            keys.push("rating");
        if (showMedia)
            keys.push("media");
        if (showDates)
            keys.push("posted");
        keys.push("order");
        if (showBooruChoice || showBooruChip)
            keys.push("booru");
        if (blacklistState !== "")
            keys.push("blacklist");
        return keys;
    }
    /// The page's filters that are pinned.
    readonly property var pinnedKeys: {
        const pins = Array.from(Prefs.searchPins);
        return filterKeys.filter(key => pins.indexOf(key) >= 0);
    }
    // What fits in the search pill, which is as wide as the row on desktop. The widths needed are
    // added up from implicit sizes, never from what shows, so showing or hiding changes none, and
    // an item that slides counts in full.
    readonly property int queryMinWidth: 120
    /// The pill's width with the query at its narrowest, no count and no items.
    readonly property real bareWidth: {
        const gap = barLayout.spacing;
        return barLayout.anchors.leftMargin + barLayout.anchors.rightMargin
            + (showSaveSearch ? saveButton.implicitWidth + gap : inputFlick.Layout.leftMargin)
            + queryMinWidth + failedBoorus.length * (failedBooruWidth + gap)
            + gap + filterButton.implicitWidth
            + gap + searchButton.Layout.leftMargin + searchButton.implicitWidth;
    }
    readonly property real pinnedWidth: {
        let sum = 0;
        for (let i = 0; i < barItems.count; ++i) {
            const slot = barItems.itemAt(i);
            if (slot && pinnedKeys.indexOf(slot.key) >= 0)
                sum += slot.fullWidth;
        }
        return sum;
    }
    /// The full width of the items on their way out, which still need their room.
    readonly property real leavingWidth: {
        let sum = 0;
        for (let i = 0; i < barItems.count; ++i) {
            const slot = barItems.itemAt(i);
            if (slot && slot.visible && pinnedKeys.indexOf(slot.key) < 0)
                sum += slot.fullWidth;
        }
        return sum;
    }
    readonly property real countWidth: barLayout.spacing + countText.Layout.leftMargin
                                       + countText.implicitWidth + countText.Layout.rightMargin
    /// Whether the pinned filters fit in the search pill.
    readonly property bool barRoomy: width >= bareWidth + pinnedWidth
    readonly property bool countFits: width >= bareWidth + pinnedWidth + leavingWidth + countWidth
    /// The filters with their own item in the search pill.
    readonly property var barKeys: barShows ? pinnedKeys : []
    readonly property bool barShows: !Shell.compact && barRoomy
    /// The items take their places at once, and the order icon changes at once: the room for them,
    /// the view or the layout changed.
    property bool barInstant: true
    function _settleBar() {
        barInstant = true;
        Qt.callLater(_releaseBar);   // after everything that changes with it
    }
    function _releaseBar() {
        barInstant = false;
    }
    onBarShowsChanged: _settleBar()
    onViewKeyChanged: _settleBar()
    Component.onCompleted: _settleBar()
    /// Changed filters that have no item in the search pill to show it.
    readonly property int badgeCount: filterKeys.filter(key => filterChanged(key)
                                                               && barKeys.indexOf(key) < 0).length

    /// The boorus (ids) that failed this Multi-Booru search.
    readonly property var failedBoorus: !multi || !showBooruChoice ? []
        : (boorus || []).map(b => b.id).filter(id => (booruStates || []).some(s => s.id === id
                                                                              && s.state === "failed"))
    readonly property int failedBooruWidth: 24

    readonly property color pendingFill: "#7561c9"
    readonly property var categoryColors: ({
        artist: Theme.red, character: Theme.green, copyright: Theme.pink,
        metadata: Theme.yellow, general: Theme.blue, deprecated: "#888f99"
    })

    implicitHeight: 44
    height: implicitHeight

    function listed(choices, selected) {
        const chosen = choices.filter(item => (selected || []).indexOf(item) >= 0);
        if (!selected || chosen.length === 0 || chosen.length === choices.length)
            return choices.slice();
        return chosen;
    }

    function reset(query, appliedFilters, appliedDates) {
        initialQuery = query || "";
        applied = appliedFilters || { rating: [], media: [], sort: "Newest" };
        dates = appliedDates || { from: "", to: "" };
        draft = initialQuery;
        draftRating = listed(ratingChoices, applied.rating);
        draftMedia = listed(mediaChoices, applied.media);
        draftSort = appliedSort;
        draftFrom = dates.from || "";
        draftTo = dates.to || "";
        dismissed = true;
        suggestIndex = -1;
        draftReset();
        // A search run again leaves the row being edited alone.
        if (!tagCard.editing)
            dismissTagCard();
        categoryTimer.restart();
    }

    function learnCategories(forBooru, categories) {
        const next = Object.assign({}, categoryCache);
        next[forBooru] = categories;
        categoryCache = next;
    }

    onSuggestionsChanged: {
        let next = null;
        for (const s of suggestions || []) {
            if (s && s.name && s.category && tagCategories[s.name] !== s.category) {
                next = next || Object.assign({}, tagCategories);
                next[s.name] = s.category;
            }
        }
        if (next)
            learnCategories(tagBooru, next);
    }
    onTagBooruChanged: categoryTimer.restart()

    // Looks up the categories of the query's tags, except the one still being typed at the caret.
    Timer {
        id: categoryTimer
        interval: 250
        onTriggered: root.lookupCategories()
    }

    function lookupCategories() {
        if (typeof categoryLookup !== "function")
            return;
        const text = input.text;
        const word = QuerySyntax.wordAt(text, input.cursorPosition);
        const typing = input.activeFocus && word.name.length > 0;
        const names = QuerySyntax.tags(text).filter(n => !(n in tagCategories) && !(typing && n === word.name));
        if (names.length === 0)
            return;
        const forBooru = tagBooru;
        categoryLookup(names.slice(0, 50), function (found, unanswered) {
            if (!root || !found)
                return;   // gone, or failed: the next search or edit asks again
            const next = Object.assign({}, root.categoryCache[forBooru] || {});
            for (const n of names.slice(0, 50).filter(n => (unanswered || []).indexOf(n) < 0))
                next[n] = found[n] || "unknown";
            root.learnCategories(forBooru, next);
        });
    }

    function releaseFocus() {
        if (input.activeFocus)
            handOverFocus();
    }

    function handOverFocus() {
        input.focus = false;
        focusReleased();
    }

    /** Focus the input with the caret at the end, the text as it is (new search). */
    function focusInput() {
        input.forceActiveFocus();
        input.cursorPosition = input.length;
    }

    /** Focus the input with the caret at the end after one trailing space (tag actions). */
    function focusEnd() {
        if (draft.length > 0 && !/\s$/.test(draft)) {
            writeText(input.text + " ");
            draft = input.text;
        }
        input.forceActiveFocus();
        input.cursorPosition = input.length;
    }

    function closeFilterPopovers() {
        _close([ratingPop, sortPop, mediaPop, datePop, optionsPop,
                ratingItemPop, mediaItemPop, orderItemPop, postedItemPop]);
    }

    /// Explicitly: a click on the opener right after opens the popover again.
    function _close(popovers) {
        for (const pop of popovers)
            if (pop.visible)
                pop.closeExplicit();
    }

    function closePopovers() {
        closeFilterPopovers();
        _close([booruPop, filterList]);
    }

    // The page's layout changed: what the popovers stand at moved or went. Selecting only when it
    // starts, since the filter list ends it as it opens.
    onSelectingChanged: if (selecting) closePopovers()
    onSafeWorkspaceChanged: closePopovers()
    Connections {
        target: Shell
        function onCompactChanged() {
            root.closePopovers();
            filtersSheet.close();
        }
    }

    // Destroyed with one open, the row gets no `closed` from it.
    Component.onDestruction: {
        for (const pop of [filterList, ratingItemPop, mediaItemPop, orderItemPop, postedItemPop,
                           booruPop, filtersSheet, ratingPop, mediaPop, sortPop, datePop,
                           optionsPop, tagCard, suggestPopup])
            Layers.remove(pop);
    }

    function toggleChoice(choices, selected, choice) {
        const next = selected.indexOf(choice) >= 0 ? selected.filter(i => i !== choice)
                                                    : selected.concat([choice]);
        return listed(choices, next);
    }

    function filterChanged(key) {
        switch (key) {
        case "rating": return draftRating.length < ratingChoices.length;
        case "media": return draftMedia.length < mediaChoices.length;
        case "posted": return dateCount > 0;
        case "order": return draftSort !== sorts[0];
        case "booru": return multi || showBooruChip;
        case "blacklist": return blacklistState === "off";
        }
        return false;
    }

    function filterName(key) {
        switch (key) {
        case "rating": return qsTr("Rating");
        case "media": return qsTr("Media");
        case "posted": return qsTr("Posted");
        case "order": return qsTr("Order");
        case "booru": return qsTr("Booru");
        case "blacklist": return qsTr("Blacklist");
        }
        return "";
    }

    /// A filter's value in words (tooltips).
    function filterValue(key) {
        switch (key) {
        case "rating":
            return draftRating.length === ratingChoices.length ? qsTr("All") : draftRating.join(", ");
        case "media":
            return draftMedia.length === mediaChoices.length ? qsTr("All")
                                                             : draftMedia.map(mediaName).join(", ");
        case "posted": return MediaLogic.postedSummary(draftFrom, draftTo).text || qsTr("Any time");
        case "order": return orderName(draftSort);
        case "booru": return multi ? qsTr("Multi-Booru") : booruEntry.name;
        case "blacklist": return blacklistState === "off" ? qsTr("Off") : qsTr("On");
        }
        return "";
    }

    function orderName(sort) {
        return sort === "Highest score" ? qsTr("Top score") : sort;
    }

    function orderIcon(sort) {
        switch (sort) {
        case "Random": return "shuffle";
        case "Oldest": return "up";
        case "Highest score": return "star";
        case "Date added": return "clock-plus";
        default: return "sort";
        }
    }

    function mediaName(choice) {
        return choice === "Animated images" ? qsTr("Animated") : choice;
    }

    function togglePin(key) {
        const pins = Array.from(Prefs.searchPins);
        Prefs.searchPins = pins.indexOf(key) >= 0 ? pins.filter(pin => pin !== key)
                                                  : pins.concat([key]);
    }

    /// Order applies at once, with whatever else is staged. The order that is applied already
    /// changes nothing on its own, so the results keep their place.
    function pickOrder(name) {
        draftSort = name;
        if (dirty || input.text !== draft)
            submit();
    }

    function showGeneral() {
        draftRating = listed(ratingChoices, draftRating.concat(["General"]));
        submit();
    }

    /// Takes the tokens that match `pattern` (space before, token) and that `take(token)` accepts
    /// out of `text.value`, each with the space after it up to `text.caret`: what is typed next goes
    /// there and still has a space before the next tag. A token the caret is in or at the end of is
    /// still being typed and stays (-1: no caret); with `text.ending` it is the only one taken.
    /// Returns the {value, caret} after that.
    function takeTokens(text, pattern, take) {
        let value = "", from = 0, caret = text.caret, m;
        while ((m = pattern.exec(text.value)) !== null) {
            const start = m.index + m[1].length;
            let end = start + m[2].length;
            const atCaret = text.caret > start && text.caret <= end;
            if (atCaret !== (text.ending === true) || !take(m[2]))
                continue;
            while (end !== text.caret && /\s/.test(text.value.charAt(end)))
                ++end;
            value += text.value.slice(from, start);
            from = end;
            if (text.caret > start)
                caret -= end - start;
        }
        return { value: value + text.value.slice(from), caret: caret };
    }

    function absorbRating(text) {
        if (!showRating)
            return text;
        const byLetter = { g: "General", s: "Sensitive", q: "Questionable", e: "Explicit" };
        return takeTokens(text, /(^|\s)(rating:[gsqe])(?=\s)/gi, function (token) {
            // Safe workspace: typed rating tokens are absorbed but change nothing.
            if (safeLocked)
                return true;
            const choice = byLetter[token.slice(-1).toLowerCase()];
            draftRating = draftRating.length === ratingChoices.length
                ? [choice] : listed(ratingChoices, draftRating.concat([choice]));
            return true;
        });
    }

    function absorbDates(text) {
        if (!showDates)
            return text;
        return takeTokens(text, /(^|\s)(date:\S+)(?=\s)/gi, function (token) {
            const bound = MediaLogic.dateToken(token);
            if (!bound) return false;
            if (bound.from !== undefined) draftFrom = bound.from;
            if (bound.to !== undefined) draftTo = bound.to;
            return true;
        });
    }

    function onDraftEdited() {
        const left = absorbRating(absorbDates({ value: input.text, caret: input.cursorPosition }));
        if (left.value !== input.text) {
            writeText(left.value);
            input.cursorPosition = left.caret;
        }
        draft = left.value;
        suggestIndex = -1;
        dismissed = false;
        suggestTerm = typedAtCaret();
        queryEdited(draft, suggestTerm);
        categoryTimer.restart();
    }

    /// The part of the tag at the caret that autocomplete completes.
    function typedAtCaret() {
        return QuerySyntax.wordAt(input.text, input.cursorPosition).typed;
    }

    /// The caret moved without an edit: the suggestions are for the tag it left.
    function onCaretMoved() {
        // `text` still has the old text when typing moves the caret.
        if (input.getText(0, input.length) !== draft || typedAtCaret() === suggestTerm)
            return;
        dismissed = true;
        suggestIndex = -1;
    }

    // Every change the field makes to its own text goes through here: one undoable step, so
    // Cmd/Ctrl+Z takes it back. Assigning `input.text` (or `draft` while it differs) would wipe
    // the undo history instead; that is right only when a new search is loaded (`reset`).
    function writeText(value) {
        QuerySyntax.setText(input.textDocument, value);
    }

    // Applies a {text, cursor} edit from QuerySyntax as if typed.
    function applyEdit(edit) {
        writeText(edit.text);
        input.cursorPosition = edit.cursor;
        onDraftEdited();
    }

    function barItem(key) {
        return barItems.itemAt(allFilterKeys.indexOf(key)).item;
    }

    /// The popover of a filter's item; null for Blacklist, which toggles at once.
    function itemPopover(key) {
        switch (key) {
        case "rating": return ratingItemPop;
        case "media": return mediaItemPop;
        case "posted": return postedItemPop;
        case "order": return orderItemPop;
        case "booru": return booruPop;
        }
        return null;
    }

    /// Opens the popover of a filter that has its item in the bar, also right after an outside press
    /// closed it (which `toggle` ignores).
    function openItem(key) {
        const pop = itemPopover(key);
        if (barKeys.indexOf(key) < 0 || !pop || pop.opened)
            return;
        if (key === "posted")
            today = MediaLogic.today();
        if (key === "booru")
            booruPop.opener = barItem(key);
        pop.openFor(barItem(key));
    }

    /// A click on a filter's item.
    function _toggleItem(key) {
        switch (key) {
        case "blacklist": blacklistToggleRequested(); break;
        case "booru": toggleBooruMenu(barItem(key)); break;
        case "posted": today = MediaLogic.today(); postedItemPop.toggle(barItem(key)); break;
        default: itemPopover(key).toggle(barItem(key));
        }
    }

    /// Shows where a filter is set, for what points at it from outside the bar (a failed booru,
    /// an empty state, inverted dates): its item's popover, else its section of the filter list. In
    /// the compact layout, which has no list, its popover at the filter button.
    function openFilterSection(key) {
        dismissed = true;
        if (filterKeys.indexOf(key) < 0) {
            // No booru filter (the view is on the default, the only usable booru): the menu still
            // shows what there is to choose.
            if (key === "booru" && (boorus || []).length > 0)
                _openAtFilterButton(booruPop);
        } else if (filterList.opened) {
            filterList.openWith(filterButton, key);
        } else if (barKeys.indexOf(key) >= 0) {
            openItem(key);
        } else if (Shell.compact) {
            if (key === "posted")
                today = MediaLogic.today();
            _openAtFilterButton({ rating: ratingPop, media: mediaPop, posted: datePop,
                                  order: sortPop, booru: booruPop }[key]);   // not Blacklist
        } else {
            filterList.openWith(filterButton, key);
        }
    }

    function _openAtFilterButton(pop) {
        if (!pop || pop.opened)
            return;
        // The booru menu only stands at the filter button: Escape gives focus back to the query.
        if (pop === booruPop)
            booruPop.opener = input;
        pop.openFor(filterButton);
    }

    /// The "Choose a booru" button of an unavailable booru's empty state, and a failed booru.
    function openBooruMenu() {
        openFilterSection("booru");
    }

    /// Opens (or closes) the booru menu at `anchor`, which opened it and gets the focus back on
    /// Escape, like the other filter popovers.
    function toggleBooruMenu(anchor) {
        if (!booruPop.visible)
            booruPop.opener = anchor;
        booruPop.toggle(anchor);
    }

    /// Phone layout: open one filter's popover from the filters sheet (`which`: booru, rating,
    /// date, sort, media, options).
    function openFilter(which, anchor) {
        switch (which) {
        case "booru": toggleBooruMenu(anchor); break;
        case "rating": ratingPop.toggle(anchor); break;
        case "date": root.today = MediaLogic.today(); datePop.toggle(anchor); break;
        case "sort": sortPop.toggle(anchor); break;
        case "media": mediaPop.toggle(anchor); break;
        case "options": optionsPop.toggle(anchor); break;
        }
    }

    // ---- a tag's boorus on hover (TagMatchCard) ----

    /// The tag under the pointer that has a card: {start, end, name, left, right} (its edges in the
    /// input), or null.
    property var hoveredTag: null
    /// The tag the card is open for.
    property var cardTag: null
    /// The card was closed over this tag: not again before the pointer left it.
    property bool cardDismissed: false
    property point lastPointer: Qt.point(-1, -1)
    property string lastText: ""

    function tagMatchRows(name) {
        return Object.prototype.hasOwnProperty.call(tagMatches || {}, name) ? tagMatches[name] : [];
    }

    function tagUnderPointer() {
        if (!multi || !showBooruChoice || !tagHover.hovered)
            return null;
        const p = tagHover.point.position;
        const inFlick = inputFlick.mapFromItem(shell, p.x, p.y).x;
        if (inFlick < 0 || inFlick > inputFlick.width)
            return null;
        const x = input.mapFromItem(shell, p.x, p.y).x;
        const tag = QuerySyntax.tagAt(input.text, input.positionAt(x, input.height / 2));
        if (!tag.name || tagMatchRows(tag.name).length === 0)
            return null;
        tag.left = input.positionToRectangle(tag.start).x;
        tag.right = input.positionToRectangle(tag.end).x;
        return x >= tag.left && x <= tag.right ? tag : null;
    }

    function isSameTag(a, b) {
        return a !== null && b !== null && a.start === b.start && a.name === b.name;
    }

    function trackPointer() {
        const p = tagHover.hovered ? tagHover.point.position : Qt.point(-1, -1);
        if (p.x === lastPointer.x && p.y === lastPointer.y)
            return;
        lastPointer = Qt.point(p.x, p.y);
        const tag = tagUnderPointer();
        // By name: typing before the tag moves it.
        if (!tag || !hoveredTag || tag.name !== hoveredTag.name)
            cardDismissed = false;
        hoveredTag = tag;
        if (tagCard.visible) {
            checkCardPointer();
        } else if (tag && !cardDismissed) {
            cardTimer.restart();
        } else {
            cardTimer.stop();
        }
    }

    function pointerTouched(p) {
        cardTimer.stop();
        hoveredTag = null;
        lastPointer = Qt.point(p.x, p.y);
    }

    /// Starts or stops the end of an open card by where the pointer is.
    function checkCardPointer() {
        if (tagCard.editing || tagCard.pointerInside || isSameTag(hoveredTag, cardTag))
            cardLeaveTimer.stop();
        else if (!cardLeaveTimer.running)
            cardLeaveTimer.start();
    }

    function openTagCard() {
        const tag = hoveredTag;
        if (!tag || cardDismissed || suggestOpen || menuOpen || tagMatchRows(tag.name).length === 0)
            return;
        const from = shell.mapFromItem(input, tag.left, 0).x;
        tagAnchor.x = Math.max(inputFlick.mapToItem(shell, 0, 0).x, from);
        tagAnchor.width = shell.mapFromItem(input, tag.right, 0).x - tagAnchor.x;
        cardTag = tag;
        tagCard.tag = tag.name;
        tagCard.openFor(tagAnchor);
    }

    /// The text changed, or something else opened at the field: no card until the pointer moves on.
    function dismissTagCard() {
        cardTimer.stop();
        cardDismissed = true;
        if (tagCard.visible)
            tagCard.closeExplicit();
    }

    function tagMatchSaving(token) {
        tagCard.saveToken = token;
    }

    /// Closes the card when the correction it waits for is stored, else its field stays open.
    function tagMatchSaved(token, ok) {
        tagCard.saved(token, ok);
    }

    onSuggestOpenChanged: if (suggestOpen) dismissTagCard()
    onMenuOpenChanged: if (menuOpen && !tagCard.editing) dismissTagCard()
    onTagMatchesChanged: if (tagCard.visible && !tagCard.editing && tagMatchRows(tagCard.tag).length === 0)
                             tagCard.closeExplicit()

    Timer {
        id: cardTimer
        interval: 350
        onTriggered: root.openTagCard()
    }
    // Long enough to get from the tag to its card.
    Timer {
        id: cardLeaveTimer
        interval: 200
        onTriggered: {
            tagCard.closeExplicit();
            if (root.hoveredTag) {
                root.cardDismissed = false;
                cardTimer.restart();
            }
        }
    }

    TagMatchCard {
        id: tagCard
        rows: root.tagMatchRows(tag)
        onPointerInsideChanged: if (visible) root.checkCardPointer()
        onEdited: (booru, match) => root.tagMatchEdited(booru, tag, match)
        onClosed: {
            cardLeaveTimer.stop();
            root.cardDismissed = true;
        }
    }

    /// The popover (or the filters sheet) the last search was sent from while it closes. Closing
    /// gives the focus back to where it was, so the field gives it up after that, unless another
    /// popover has it by then.
    property var _searchedFrom: null

    function _itemPopClosed(pop) {
        if (_searchedFrom !== pop)
            return;
        _searchedFrom = null;
        if (!menuOpen)
            handOverFocus();
    }

    function submit() {
        // Text set without keystrokes (accessibility, dictation) does not emit textEdited.
        if (input.text !== draft)
            onDraftEdited();
        const edited = draft !== initialQuery;
        // `{cat ~ }` -> `cat`: drop the empty slots an auto-closed group left behind.
        if (/[{}~]/.test(draft)) {
            const tidy = QuerySyntax.tidy(draft);
            if (tidy !== draft.trim()) {
                writeText(tidy);
                draft = tidy;
            }
        }
        // Search ends a token the caret is still at. A `rating:` at the very end stays in the text, and
        // so does one that was loaded: in a narrowed Rating filter it would widen the search.
        let value = draft;
        if (edited)
            value = absorbRating({ value: value, caret: input.cursorPosition, ending: true }).value;
        const dated = absorbDates({ value: value + " ", caret: -1 }).value;
        if (dated !== value + " ")
            value = dated.replace(/\s+$/, "");
        value = value.replace(/[ \t]{2,}/g, " ").replace(/^ /, "");
        if (value !== draft) {
            writeText(value);
            draft = value;
        }
        if (showDates && datesInverted) {
            booruPop.closeExplicit();
            openFilterSection("posted");
            return;
        }
        // The booru menu and the filter list stay: their choices search while they are open.
        _searchedFrom = [orderItemPop, postedItemPop, filtersSheet].find(pop => pop.visible)
            || _searchedFrom;
        closeFilterPopovers();
        dismissed = true;
        suggestIndex = -1;
        const filters = { rating: draftRating.slice(), media: draftMedia.slice(), sort: draftSort };
        if (showDates) {
            filters.postedFrom = draftFrom;
            filters.postedTo = draftTo;
        }
        releaseFocus();
        search(value, filters);
    }

    function insertSuggestion(suggestion) {
        if (!suggestion)
            return;
        // Keeps the word's `-`, `{`, `~` prefix and closing `}`.
        const edit = QuerySyntax.replaceWord(input.text, input.cursorPosition, suggestion.name);
        writeText(edit.text);
        draft = edit.text;
        input.cursorPosition = edit.cursor;
        dismissed = true;
        suggestIndex = -1;
        suggestTerm = "";
        queryEdited(draft, "");
        categoryTimer.restart();
        input.forceActiveFocus();
    }

    function mediaIcon() {
        if (draftMedia.length === 1 && draftMedia[0] === "Videos") return "film";
        if (draftMedia.length === 1 && draftMedia[0] === "Animated images") return "animate";
        return "image";
    }

    // Staged dates start resolving after a short pause so Search usually finds ids ready.
    Timer {
        id: stageTimer
        interval: 350
        onTriggered: root.datesStaged(root.draftFrom, root.draftTo)
    }
    onDraftFromChanged: if (showDates && !datesInverted) stageTimer.restart()
    onDraftToChanged: if (showDates && !datesInverted) stageTimer.restart()

    // ---- search row ----
    RowLayout {
        id: searchRow
        anchors.fill: parent
        visible: !root.selecting
        onVisibleChanged: root._settleBar()
        spacing: 8

        // The menu button on an opaque circle, like the navigation pill: the row floats over
        // thumbnails. It keeps its touch size, which is larger.
        Rectangle {
            objectName: "menuCircle"
            visible: root.showMenuButton && Shell.compact && !Shell.navPill   // as MenuButton
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 38
            implicitHeight: 38
            radius: 19
            color: "#1d222b"
            border.width: 1
            border.color: Theme.toolbarBorder
            MenuButton {
                objectName: "menuButton"
                anchors.centerIn: parent
                cornerRadius: 15
                leftInset: (width - 30) / 2
                rightInset: leftInset
                topInset: (height - 30) / 2
                bottomInset: topInset
            }
        }

        Rectangle {
            id: shell
            objectName: "searchPill"
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            radius: 19
            color: Theme.fieldBg
            border.width: 1
            border.color: input.activeFocus ? Theme.focus : Theme.fieldBorder

            // Where the pointer is, for the tag's card. Not for touch, which can't hover.
            HoverHandler {
                id: tagHover
                enabled: root.multi
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad | PointerDevice.Stylus
                onPointChanged: root.trackPointer()
                onHoveredChanged: root.trackPointer()
            }
            Item {
                id: tagAnchor
                height: parent.height
            }

            RowLayout {
                id: barLayout
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 4
                spacing: 2

                PillButton {
                    id: saveButton
                    Layout.margins: -reach
                    objectName: "saveButton"
                    visible: root.showSaveSearch
                    iconName: "saved"
                    label: root.bookmarkLabel
                    iconColor: root.saved ? Theme.blue : Theme.textMuted
                    active: root.saved
                    focusPolicy: Qt.TabFocus
                    Accessible.checkable: true
                    Accessible.checked: root.saved
                    onClicked: root.bookmarkRequested()
                }

                // A single-line TextEdit (not TextInput) so QueryHighlighter can color the query;
                // the Flickable scrolls it horizontally to keep the caret in view.
                Flickable {
                    id: inputFlick
                    Layout.fillWidth: true
                    Layout.minimumWidth: root.queryMinWidth
                    Layout.leftMargin: root.showSaveSearch ? 0 : 10
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredHeight: input.implicitHeight
                    clip: true
                    interactive: false
                    contentWidth: input.width
                    contentHeight: input.height
                    boundsBehavior: Flickable.StopAtBounds

                    function keepVisible(r) {
                        if (r.x < contentX)
                            contentX = r.x;
                        else if (r.x + r.width > contentX + width)
                            contentX = r.x + r.width - width;
                        contentX = Math.max(0, Math.min(contentX, contentWidth - width));
                    }

                    TextEdit {
                        id: input
                        width: Math.max(inputFlick.width, implicitWidth + 2)
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.NoWrap
                        color: Theme.text
                        selectionColor: "#664d6a96"
                        selectedTextColor: Theme.text
                        font.pixelSize: 14
                        font.family: Theme.fontFamily
                        selectByMouse: true
                        activeFocusOnTab: true
                        inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                        Accessible.name: qsTr("Tags")
                        text: root.draft
                        // The edit added one line break and nothing else: Enter on an on-screen
                        // keyboard, which types it instead of sending a key.
                        property bool enterTyped: false
                        function enter() {
                            if (root.suggestOpen && root.highlighted >= 0)
                                root.insertSuggestion(root.suggestions[root.highlighted]);
                            else
                                root.submit();
                        }
                        onTextEdited: {
                            if (enterTyped) {
                                enterTyped = false;
                                const at = cursorPosition;
                                root.writeText(text.replace("\n", ""));
                                cursorPosition = Math.max(0, at - 1);
                                root.onDraftEdited();
                                enter();
                                return;
                            }
                            // Pasted line breaks become spaces: the query is one line.
                            if (/[\r\n]/.test(text)) {
                                const pos = cursorPosition;
                                root.writeText(text.replace(/[\r\n]+/g, " "));
                                cursorPosition = Math.min(pos, length);
                            }
                            root.onDraftEdited();
                        }
                        onTextChanged: {
                            // Also emitted when only the colors change.
                            if (text !== root.lastText) {
                                enterTyped = text.length === root.lastText.length + 1
                                          && text.replace("\n", "") === root.lastText;
                                root.lastText = text;
                                // A search run again may tidy the text under an edit.
                                if (!tagCard.editing || QuerySyntax.tags(text).indexOf(tagCard.tag) < 0)
                                    root.dismissTagCard();
                            }
                        }
                        onPreeditTextChanged: root.dismissTagCard()
                        onActiveFocusChanged: {
                            if (activeFocus && root.typedAtCaret() === root.suggestTerm)
                                root.dismissed = false;
                        }
                        onCursorPositionChanged: root.onCaretMoved()
                        onCursorRectangleChanged: inputFlick.keepVisible(cursorRectangle)

                        QueryHighlighter {
                            document: input.textDocument
                            tagCategories: root.tagCategories
                            categoryColors: root.categoryColors
                            local: root.localSyntax
                            showIncomplete: !input.activeFocus
                            textColor: Theme.text
                            faintColor: Theme.textFaint
                            mutedColor: Theme.textMuted
                            orColor: Theme.queryOr
                            invalidColor: Theme.danger
                        }

                        // Qt goes on with a hovering mouse where a finger was: no pointer rests there.
                        PointHandler {
                            enabled: root.multi
                            acceptedDevices: PointerDevice.TouchScreen
                            onPointChanged: if (active) root.pointerTouched(shell.mapFromItem(input, point.position))
                            onActiveChanged: if (active) root.pointerTouched(shell.mapFromItem(input, point.position))
                        }

                        Text {
                            visible: input.text.length === 0 && !input.preeditText
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Search tags…")
                            color: Theme.textFaint
                            font: input.font
                        }

                        Keys.onPressed: event => {
                            const plain = (event.modifiers & ~Qt.ShiftModifier) === 0 && input.selectedText === "";
                            // Many layouts type `{` with Option or AltGr, which may arrive as Ctrl+Alt.
                            const brace = event.text === "{"
                                && ((event.modifiers & Qt.AltModifier)
                                    || !(event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)));
                            let group = null;
                            if (brace && input.selectedText !== "")
                                group = QuerySyntax.wrapGroup(input.text, input.selectionStart, input.selectionEnd);
                            else if (brace)
                                group = QuerySyntax.openGroup(input.text, input.cursorPosition);
                            else if (plain && event.key === Qt.Key_Space && event.modifiers === 0)
                                group = QuerySyntax.advanceGroup(input.text, input.cursorPosition);
                            else if (plain && event.key === Qt.Key_Backspace && event.modifiers === 0)
                                group = QuerySyntax.removeEmptyGroup(input.text, input.cursorPosition);
                            if (group) {
                                root.applyEdit(group);
                                event.accepted = true;
                                return;
                            }
                            if ((event.key === Qt.Key_Down || event.key === Qt.Key_Up) && root.suggestOpen) {
                                const delta = event.key === Qt.Key_Down ? 1 : -1;
                                root.suggestIndex = Math.max(0, Math.min(root.suggestions.length - 1,
                                                                        root.suggestIndex + delta));
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Tab && root.suggestOpen) {
                                root.insertSuggestion(root.suggestions[Math.max(0, root.highlighted)]);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
                                // TextEdit would insert a tab; move focus like TextInput does.
                                const next = input.nextItemInFocusChain(event.key === Qt.Key_Tab);
                                if (next)
                                    next.forceActiveFocus(event.key === Qt.Key_Tab ? Qt.TabFocusReason
                                                                                   : Qt.BacktabFocusReason);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                input.enter();
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Escape && (root.menuOpen || root.suggestOpen)) {
                                root.closePopovers();
                                root.dismissed = true;
                                root.suggestIndex = -1;
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Escape) {
                                root.releaseFocus();
                                event.accepted = true;
                            }
                        }
                    }
                }

                // How many posts the search matches (Explore).
                Text {
                    id: countText
                    textFormat: Text.PlainText
                    objectName: "resultTotal"
                    // In the filters sheet on phones.
                    visible: root.resultTotalLabel !== "" && !Shell.compact && root.countFits
                    Layout.alignment: Qt.AlignVCenter
                    Layout.leftMargin: 6
                    Layout.rightMargin: 8
                    transform: Translate { x: barEnd.slack }
                    text: root.resultTotalLabel
                    color: Theme.textMuted
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                }

                // The boorus that failed this Multi-Booru search.
                Repeater {
                    model: root.multi && root.showBooruChoice ? root.boorus : []
                    delegate: Item {
                        id: failedBooru
                        required property var modelData
                        objectName: "failedBooru"
                        visible: root.failedBoorus.indexOf(modelData.id) >= 0
                        transform: Translate { x: barEnd.slack }
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: root.failedBooruWidth
                        implicitHeight: 30
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("Booru: %1").arg(modelData.name)
                        Accessible.onPressAction: root.openBooruMenu()
                        BooruIcon {
                            anchors.centerIn: parent
                            failed: true
                            icon: failedBooru.modelData.icon || ""
                            name: failedBooru.modelData.name
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onPressed: root.dismissed = true
                            onClicked: root.openBooruMenu()
                        }
                    }
                }

                // The pinned filters and the filter button. The layout places on whole pixels; in here
                // sliding items are exactly where they should be, and what stands left of them
                // follows by `slack`.
                Item {
                    id: barEnd
                    readonly property real slack: width - barRow.width
                    Layout.alignment: Qt.AlignVCenter
                    Layout.leftMargin: -filterButton.reach
                    Layout.rightMargin: -filterButton.reach
                    implicitWidth: barRow.width
                    implicitHeight: 30

                    Row {
                        id: barRow
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter

                        // Every filter keeps its item, shown or not, so a change of which ones there
                        // are never replaces the one just clicked. The space after an item is part of
                        // its slot and goes with it.
                        Repeater {
                            id: barItems
                            model: root.allFilterKeys
                            delegate: Item {
                                id: slot
                                required property string modelData
                                readonly property string key: modelData
                                readonly property bool shown: root.barKeys.indexOf(key) >= 0
                                readonly property alias item: barItem
                                readonly property real fullWidth: barItem.implicitWidth + barLayout.spacing

                                width: fullWidth * slide.value
                                height: barItem.height
                                visible: shown || slide.value > 0
                                opacity: slide.value
                                enabled: false
                                onShownChanged: {
                                    // Before it is disabled, which would drop the focus.
                                    if (!shown && barItem.activeFocus)
                                        filterButton.forceActiveFocus(Qt.TabFocusReason);
                                    enabled = shown;
                                    slide.on = shown;
                                }

                                Spread {
                                    id: slide
                                    instant: root.barInstant || !searchRow.visible
                                }
                                BarItem {
                                    id: barItem
                                    key: slot.key
                                    row: root
                                    spread: slide.value
                                    open: {
                                        const pop = root.itemPopover(key);
                                        return pop !== null && pop.visible && pop.anchor === barItem;
                                    }
                                    onActivated: root._toggleItem(key)
                                    // A popover that closes gives the focus back to where it was.
                                    onFocusChanged: {
                                        if (focus && !slot.shown)
                                            filterButton.forceActiveFocus(Qt.TabFocusReason);
                                    }
                                }
                            }
                        }

                        PillButton {
                            id: filterButton
                            objectName: "filterButton"
                            iconName: "sliders"
                            label: qsTr("Filters")
                            iconSize: 17
                            active: filtersSheet.visible || filterList.visible
                            focusPolicy: Qt.TabFocus
                            onPressed: root.dismissed = true
                            onClicked: {
                                if (Shell.compact)
                                    filtersSheet.open();
                                else
                                    filterList.toggle(filterButton);
                            }
                            Badge {
                                objectName: "filterBadge"
                                count: root.badgeCount
                                anchors.rightMargin: filterButton.reach
                                anchors.topMargin: filterButton.reach
                            }
                        }
                    }
                }

                // Search: the pending state only changes the fill.
                Rectangle {
                    id: searchButton
                    objectName: "searchButton"
                    // Phone layout: the keyboard's Enter and the filters sheet search too.
                    readonly property bool shown: !Shell.compact || root.dirty
                    visible: shown
                    enabled: shown
                    Layout.alignment: Qt.AlignVCenter
                    Layout.leftMargin: 2   // 4 px from the filter button, with the spacing
                    implicitWidth: 30
                    implicitHeight: 30
                    radius: 15
                    color: root.dirty ? (searchArea.containsMouse ? Qt.lighter(root.pendingFill, 1.12) : root.pendingFill)
                                      : (searchArea.containsMouse ? Theme.iconHover : "transparent")
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.onPressAction: root.submit()
                    Accessible.name: qsTr("Search")
                    Icon {
                        anchors.centerIn: parent
                        name: "search"
                        size: 16
                        color: root.dirty ? "#ffffff" : Theme.text
                    }
                    MouseArea {
                        id: searchArea
                        anchors.fill: parent
                        anchors.margins: -Math.max(0, (Theme.touchTarget - 30) / 2)
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.submit()
                    }
                    PbToolTip {
                        text: qsTr("Search")
                        visible: searchArea.containsMouse && !searchArea.pressed
                    }
                    Keys.onPressed: event => {
                        switch (event.key) {
                        case Qt.Key_Space:
                        case Qt.Key_Return:
                        case Qt.Key_Enter:
                            if (!event.isAutoRepeat)
                                root.submit();
                            event.accepted = true;
                            break;
                        }
                    }
                    FocusRing { baseRadius: 15; shown: searchButton.activeFocus }
                }
            }
        }
    }

    FiltersSheet {
        id: filtersSheet
        row: root
        onAboutToShow: root._searchedFrom = null
        onClosed: root._itemPopClosed(filtersSheet)
    }

    // ---- selection bar ----
    Rectangle {
        objectName: "selectionPill"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        height: 38
        visible: root.selecting
        radius: 19
        color: "#1d222b"
        border.width: 1
        border.color: Theme.toolbarBorder

        RowLayout {
            id: selectionBar
            // Not `fill`: the taller touch targets of the phone layout would hang from the top.
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 4
            anchors.rightMargin: 4
            // The touch targets of the phone layout hold their own space, and leave none to spare.
            spacing: Shell.compact ? 0 : 8

            SelectionButton {
                objectName: "exitSelection"
                iconName: "x"
                label: qsTr("Exit selection")
                shortcut: "Esc"
                onClicked: root.exitSelection()
            }
            PbCheckBox {
                objectName: "selectAll"
                visible: !root.multi && !Shell.compact   // in the ⋮ menu on phones
                tristate: true
                checkState: root.allQuery ? Qt.Checked : (root.selectedCount > 0 ? Qt.PartiallyChecked : Qt.Unchecked)
                nextCheckState: function () { return checkState; }
                Accessible.name: qsTr("Select all")
                onClicked: root.selectAllRequested()
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: Shell.compact
                elide: Text.ElideRight
                text: Shell.compact ? String(root.selectedCount)
                    : root.allQuery ? qsTr("All %1 matching posts selected").arg(root.selectedCount)
                                    : qsTr("%1 selected").arg(root.selectedCount)
                color: Theme.text
                font.pixelSize: Theme.fontSize
                font.weight: Font.Medium
                font.family: Theme.fontFamily
            }
            PbButton {
                visible: !Shell.compact   // in the ⋮ menu on phones
                text: qsTr("Deselect all")
                variant: "quiet"
                implicitHeight: 30
                onClicked: root.deselectRequested()
            }
            Item { Layout.fillWidth: true; visible: !Shell.compact }
            SelectionButton {
                id: bulkAlbumButton
                iconName: "book-image"
                label: qsTr("Add to album")
                onClicked: root.albumRequested(bulkAlbumButton)
            }
            SelectionButton {
                iconName: "heart"
                label: qsTr("Favorite / unfavorite")
                onClicked: root.favoriteRequested()
            }
            SelectionButton {
                iconName: "download"
                label: qsTr("Download originals")
                onClicked: root.downloadRequested()
            }
            SelectionButton {
                visible: root.removable
                iconName: "trash"
                label: qsTr("Remove from collection")
                shortcut: "Mod+Backspace"
                onClicked: root.removeRequested()
            }
            SelectionButton {
                id: moreButton
                visible: Shell.compact
                iconName: "ellipsis-vertical"
                label: qsTr("More")
                onClicked: root.moreRequested(moreButton)
            }
        }
    }

    // ---- small helpers ----
    // Phone layout: the button keeps its touch size, but its fill stays inside the pill.
    // A round button in the search pill, drawn 30 wide. In the phone layout a finger hits it up to
    // `reach` past that on each side; the layout does not count the reach.
    component PillButton: IconButton {
        readonly property real reach: (width - 30) / 2
        implicitWidth: Math.max(30, Theme.touchTarget)
        implicitHeight: implicitWidth
        cornerRadius: 15
        leftInset: reach
        rightInset: reach
        topInset: reach
        bottomInset: reach
    }
    component SelectionButton: IconButton {
        topInset: Shell.compact ? (height - 30) / 2 : 0
        bottomInset: topInset
    }
    component Badge: Rectangle {
        property int count: 0
        visible: count > 0
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: 0
        anchors.topMargin: 0
        width: Math.max(14, badgeText.implicitWidth + 6)
        height: 14
        radius: 7
        color: Theme.blue
        Text {
            id: badgeText
            textFormat: Text.PlainText
            anchors.centerIn: parent
            text: parent.count
            color: "#10192a"
            font.pixelSize: 10
            font.weight: Font.Bold
            font.family: Theme.fontFamily
        }
    }

    // The popover of Rating and Media: a title that turns into the name of the choice under the
    // pointer or with keyboard focus, "Reset" while the filter is changed, and the control below.
    component ChoicePopover: Popover {
        id: choicePop
        property string title
        property string hoveredName
        property bool changed: false
        default property alias control: choiceSlot.data
        signal resetRequested()
        onOpened: Layers.push(choicePop, function () { choicePop.closeExplicit(); })
        onClosed: Layers.remove(choicePop)
        ColumnLayout {
            id: choiceSlot
            spacing: 4
            RowLayout {
                Layout.preferredWidth: 190
                Layout.preferredHeight: 24   // with and without Reset
                spacing: 8
                PopoverTitle {
                    objectName: "filterTitle"
                    text: choicePop.hoveredName || choicePop.title
                    Layout.leftMargin: 4
                    Layout.fillWidth: true
                }
                PbButton {
                    objectName: "filterReset"
                    visible: choicePop.changed
                    text: qsTr("Reset")
                    variant: "quiet"
                    implicitHeight: 24
                    leftPadding: 8
                    rightPadding: 8
                    font.pixelSize: 12
                    focusPolicy: Qt.TabFocus
                    onClicked: choicePop.resetRequested()
                }
            }
        }
    }
    component RatingPopover: ChoicePopover {
        id: ratingChoicePop
        required property Item row
        title: qsTr("Rating")
        hoveredName: popoverDots.hoveredName
        changed: row.filterChanged("rating")
        onResetRequested: row.draftRating = row.ratingChoices.slice()
        RatingDots {
            id: popoverDots
            Layout.leftMargin: 4
            Layout.preferredHeight: 28
            interactive: true
            dot: 16
            gap: 12
            selected: ratingChoicePop.row.draftRating
            onToggled: choice => ratingChoicePop.row.draftRating = ratingChoicePop.row.toggleChoice(
                ratingChoicePop.row.ratingChoices, ratingChoicePop.row.draftRating, choice)
        }
    }
    component MediaPopover: ChoicePopover {
        id: mediaChoicePop
        required property Item row
        title: qsTr("Media")
        hoveredName: row.mediaName(popoverMedia.hoveredName)
        changed: row.filterChanged("media")
        onResetRequested: row.draftMedia = row.mediaChoices.slice()
        MediaToggles {
            id: popoverMedia
            interactive: true
            selected: mediaChoicePop.row.draftMedia
            onToggled: choice => mediaChoicePop.row.draftMedia = mediaChoicePop.row.toggleChoice(
                mediaChoicePop.row.mediaChoices, mediaChoicePop.row.draftMedia, choice)
        }
    }
    // The orders in words, one choice.
    component OrderPopover: Popover {
        id: orderPop
        required property Item row
        signal picked(string sort)
        onOpened: Layers.push(orderPop, function () { orderPop.closeExplicit(); })
        onClosed: Layers.remove(orderPop)
        ColumnLayout {
            spacing: 2
            PopoverTitle { text: orderPop.row.filterName("order"); Layout.leftMargin: 4 }
            Repeater {
                model: orderPop.row.sorts
                delegate: RadioButton {
                    id: radio
                    required property string modelData
                    objectName: "orderRow"
                    text: orderPop.row.orderName(modelData)
                    Layout.preferredWidth: 190
                    checked: orderPop.row.draftSort === modelData
                    onClicked: orderPop.picked(modelData)
                    implicitHeight: 28
                    spacing: 10
                    padding: 4
                    indicator: Rectangle {
                        x: radio.leftPadding
                        y: (radio.height - height) / 2
                        width: 18; height: 18; radius: 9
                        color: Theme.fieldBg
                        border.width: 1
                        border.color: radio.checked ? Theme.accent : "#46506a"
                        Rectangle {
                            anchors.centerIn: parent
                            visible: radio.checked
                            width: 10; height: 10; radius: 5
                            color: Theme.accent
                        }
                    }
                    contentItem: Text {
                        textFormat: Text.PlainText
                        leftPadding: radio.indicator.width + radio.spacing
                        text: radio.text
                        color: Theme.text
                        verticalAlignment: Text.AlignVCenter
                        font.pixelSize: Theme.fontSize
                        font.family: Theme.fontFamily
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }
            }
        }
    }

    // ---- filter popovers ----
    BooruMenu {
        id: booruPop
        lively: anchor !== null && anchor === root.barItem("booru")
        boorus: root.boorus
        showSwitch: root.showBooruChoice
        current: root.booru
        multi: root.multi
        leftOut: root.leftOut
        states: root.booruStates
        onOpened: Layers.push(booruPop, function () { booruPop.closeExplicit(); })
        onAboutToShow: root._searchedFrom = null
        onClosed: {
            Layers.remove(booruPop);
            root._itemPopClosed(booruPop);
        }
        onPicked: id => {
            if (id === root.booru)
                return;
            // The page searches. A tick or the switch does too, but leaves the menu open.
            if (visible)
                root._searchedFrom = booruPop;
            root.booruPicked(id);
        }
        onMultiToggled: on => root.multiToggled(on)
        onLeftOutToggled: (id, leftOut) => root.leftOutToggled(id, leftOut)
        onRetried: id => root.booruRetried(id)
    }

    FilterList {
        id: filterList
        row: root
        onAboutToShow: {
            root.dismissed = true;
            root.dismissTagCard();
            if (root.selecting)
                root.exitSelection();
        }
        onSearched: if (!root.menuOpen) root.handOverFocus()
    }

    // Of the items in the bar.
    RatingPopover { id: ratingItemPop; objectName: "ratingItemPop"; row: root; lively: true }
    MediaPopover { id: mediaItemPop; objectName: "mediaItemPop"; row: root; lively: true }
    OrderPopover {
        id: orderItemPop
        objectName: "orderItemPop"
        lively: true
        row: root
        onPicked: sort => {
            root.pickOrder(sort);
            if (visible)   // after a search it is closing already, or gone
                closeExplicit();
        }
        onAboutToShow: root._searchedFrom = null
        onClosed: root._itemPopClosed(orderItemPop)
    }
    Popover {
        id: postedItemPop
        objectName: "postedItemPop"
        lively: true
        onOpened: Layers.push(postedItemPop, function () { postedItemPop.closeExplicit(); })
        onAboutToShow: root._searchedFrom = null
        onClosed: {
            Layers.remove(postedItemPop);
            root._itemPopClosed(postedItemPop);
        }
        PostedEditor {
            row: root
            width: 264
        }
    }

    // Of the filters sheet (phone layout). An order picked there waits for its Search button.
    RatingPopover { id: ratingPop; objectName: "ratingPop"; row: root }
    MediaPopover { id: mediaPop; objectName: "mediaPop"; row: root }
    OrderPopover { id: sortPop; objectName: "sortPop"; row: root; onPicked: sort => root.draftSort = sort }
    Popover {
        id: datePop
        objectName: "datePop"
        onOpened: Layers.push(datePop, function () { datePop.closeExplicit(); })
        onClosed: Layers.remove(datePop)
        PostedEditor {
            row: root
            width: 264
        }
    }

    Popover {
        id: optionsPop
        objectName: "optionsPop"
        onOpened: Layers.push(optionsPop, function () { optionsPop.closeExplicit(); })
        onClosed: Layers.remove(optionsPop)
        ColumnLayout {
            width: 220
            spacing: 6
            PopoverTitle { text: qsTr("Thumbnail size"); Layout.leftMargin: 4 }
            PbSlider {
                Layout.fillWidth: true
                from: 110
                to: 300
                stepSize: 5
                value: Prefs.rowHeight
                Accessible.name: qsTr("Thumbnail size")
                onMoved: Prefs.rowHeight = Math.round(value)
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.topMargin: 4
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Rounded corners")
                    color: Theme.text
                    font.pixelSize: Theme.fontSize
                    font.family: Theme.fontFamily
                }
                PbSwitch {
                    checked: !Prefs.squareTiles
                    Accessible.name: qsTr("Rounded corners")
                    onToggled: Prefs.squareTiles = !checked
                }
            }
        }
    }

    // ---- autocomplete ----
    Popup {
        id: suggestPopup
        parent: shell
        y: shell.height + 6
        // Phone layout: the whole row wide (the field alone is too narrow for tag names).
        x: Shell.compact ? -shell.x : 0
        width: Shell.compact ? root.width : shell.width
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
            currentIndex: root.highlighted
            boundsBehavior: Flickable.StopAtBounds
            onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
            delegate: Rectangle {
                id: sRow
                required property var modelData
                required property int index
                width: ListView.view.width
                height: 32
                radius: Theme.radiusMenuItem
                color: index === root.highlighted ? Theme.popupActive
                    : sArea.containsMouse ? Theme.popupHover : "transparent"
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.name
                Text {
                    textFormat: Text.PlainText
                    anchors.verticalCenter: parent.verticalCenter
                    x: 10
                    width: parent.width - 100
                    text: MediaLogic.tagDisplayName(sRow.modelData.name)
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
                    onClicked: root.insertSuggestion(sRow.modelData)
                }
            }
        }
        onVisibleChanged: if (visible) Layers.push(suggestPopup, function () {
            root.dismissed = true; root.suggestIndex = -1; })
                          else Layers.remove(suggestPopup)
    }
}
