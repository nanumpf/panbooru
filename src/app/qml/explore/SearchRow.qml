import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Panbooru

// Gallery search row (UI Decisions sections 2, 24, 25): save-search button, one shared field with
// the query input and rating / date / sort / media icon buttons at its right edge, the Search
// button (pending highlight, no layout shift) and, after a separator, Gallery options. While a
// multi-selection exists the sticky selection bar replaces it.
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
// without its `-`, `{` or `~` (OR groups), which a picked suggestion keeps.
//
// The field colors the query (QueryHighlighter): tags by category, OR marks, meta-tags, and broken
// syntax underlined. Categories come from suggestions and from `categoryLookup(names, done)`,
// which the page sets: `done({name: category})`; they are kept per `booru`. `localSyntax` also
// flags what the local search cannot apply.
//
// Booru (Explore): `booru` is the view's, `boorus` the usable ones (BoorusController.usable),
// `defaultBooru` the default. The layers icon, the first filter icon, toggles Multi-Booru
// (`multiToggled(on)`) on a click and opens the booru menu on a right-click, press and hold, or
// Down while focused; it is hidden while fewer than two boorus are usable, unless `multi` is
// on outside a safe workspace. A view on another booru than the default shows that booru's icon
// and name at the field's left (not part of the query); a click on them opens the same menu.
// Picking another booru emits `booruPicked(id)`.
//
// `multi`, `leftOut` and `booruStates` (ExploreSearch.booruStates) are the view's. With `multi` the
// field's left shows no booru, each failed booru stands crossed out left of the layers icon (a
// click opens the menu), suggestions and tag colors are the default booru's, and there is no
// "select all" (it would stand for the whole search). The menu also emits
// `leftOutToggled(id, leftOut)` and `booruRetried(id)`.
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
    property bool showRating: true         // also absorbs typed `rating:x` tokens into the filter
    // A safe workspace shows only General posts: the rating popover shows the effective filter
    // (General, if the view's own filter has it) and locks the other ratings. `draftRating` keeps
    // the view's own filter; it is intersected by the backend, never rewritten here.
    readonly property bool safeLocked: showRating && Workspace.safeMode
    property bool showMedia: true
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
    property bool floating: false          // opaque backing fades in while scrolled
    property bool restrictedFocus: false
    // Tag blacklist (docs/features/tag-blacklist.md). blacklistState: "" (list empty, nothing
    // shown), "on" (the search was sent with blacklisted tags) or "off" (searched without the
    // blacklist): a quiet eye + "Blacklist on" / "Blacklist off" before the filter buttons that
    // emits blacklistToggleRequested. blacklistTooltip is its tooltip, StyledText (Explore lists
    // the tags left out and the ones skipped).
    /// Posts the applied search matches, -1 while unknown: a quiet "1,234 posts" before the
    /// blacklist pill, "1,200/1,234 posts" when the blacklist hid some (Explore).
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
                                     || tagCard.editing
    readonly property bool fieldFocused: input.activeFocus
    readonly property bool dirty: draft.trim() !== initialQuery.trim()
        || draftRating.join("\0") !== appliedRating.join("\0")
        || draftMedia.join("\0") !== appliedMedia.join("\0")
        || draftSort !== appliedSort
        || (showDates && (draftFrom !== (dates.from || "") || draftTo !== (dates.to || "")))
    readonly property alias inputItem: input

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
    signal blacklistToggleRequested()   // "Blacklist on" / "Blacklist off" clicked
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
    property string today: MediaLogic.today()

    readonly property var appliedRating: listed(ratingChoices, applied.rating)
    readonly property var appliedMedia: listed(mediaChoices, applied.media)
    readonly property string appliedSort: sorts.indexOf(applied.sort) >= 0 ? applied.sort : sorts[0]
    readonly property bool suggestOpen: input.activeFocus && !dismissed && suggestions.length > 0
                                        && !menuOpen
    readonly property int highlighted: suggestIndex < 0 ? -1 : Math.min(suggestIndex, suggestions.length - 1)
    readonly property int dateCount: (draftFrom ? 1 : 0) + (draftTo ? 1 : 0)
    readonly property bool datesInverted: MediaLogic.rangeInverted(draftFrom, draftTo)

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
        categoryLookup(names.slice(0, 50), function (found) {
            const next = Object.assign({}, root.categoryCache[forBooru] || {});
            for (const n of names.slice(0, 50))
                next[n] = (found && found[n]) || "unknown";
            root.learnCategories(forBooru, next);
        });
    }

    function releaseFocus() {
        if (!input.activeFocus)
            return;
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
        ratingPop.close(); sortPop.close(); mediaPop.close(); datePop.close(); optionsPop.close();
    }

    function closePopovers() {
        closeFilterPopovers();
        booruPop.close();
    }

    function toggleChoice(choices, selected, choice) {
        const next = selected.indexOf(choice) >= 0 ? selected.filter(i => i !== choice)
                                                    : selected.concat([choice]);
        return listed(choices, next);
    }

    function absorbRating(value, ratings) {
        if (!showRating)
            return { value: value, ratings: ratings };
        // Safe workspace: typed rating tokens are absorbed but change nothing.
        const keep = safeLocked;
        const re = /(^|\s)rating:([gsqe])(?=\s)/gi;
        if (!re.test(value))
            return { value: value, ratings: ratings };
        const byLetter = { g: "General", s: "Sensitive", q: "Questionable", e: "Explicit" };
        let next = ratings.slice();
        const replaced = value.replace(/(^|\s)rating:([gsqe])(?=\s)/gi, function (full, lead, letter) {
            const choice = byLetter[letter.toLowerCase()];
            if (!choice) return full;
            if (keep) return lead;
            if (next.length === ratingChoices.length) next = [choice];
            else if (next.indexOf(choice) < 0) next = next.concat([choice]);
            return lead;
        });
        return { value: replaced.replace(/[ \t]{2,}/g, " ").replace(/^ /, ""),
                 ratings: listed(ratingChoices, next) };
    }

    function absorbDates(value) {
        if (!showDates || !/(^|\s)date:\S+(?=\s)/i.test(value))
            return value;
        return value.replace(/(^|\s)(date:\S+)(?=\s)/gi, function (full, lead, token) {
            const bound = MediaLogic.dateToken(token);
            if (!bound) return full;
            if (bound.from !== undefined) root.draftFrom = bound.from;
            if (bound.to !== undefined) root.draftTo = bound.to;
            return lead;
        }).replace(/[ \t]{2,}/g, " ").replace(/^ /, "");
    }

    function onDraftEdited() {
        const absorbed = absorbRating(absorbDates(input.text), draftRating);
        if (absorbed.value !== input.text) {
            const pos = input.cursorPosition;
            writeText(absorbed.value);
            input.cursorPosition = Math.min(pos, input.length);
        }
        draft = absorbed.value;
        draftRating = absorbed.ratings;
        suggestIndex = -1;
        dismissed = false;
        queryEdited(draft, QuerySyntax.wordAt(input.text, input.cursorPosition).typed);
        categoryTimer.restart();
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

    /// Opens the booru menu at the booru shown at the field's left, else the layers icon (the
    /// "Choose a booru" button of an unavailable booru's empty state).
    function openBooruMenu() {
        if (booruPop.visible)
            return;
        dismissed = true;
        toggleBooruMenu(booruChip.visible ? booruChip : booruButton.visible ? booruButton : shell);
    }

    /// Opens (or closes) the booru menu at `anchor`. Escape gives focus back like the other filter
    /// popovers: to the button that opened it, or to the query when opened from inside the field.
    function toggleBooruMenu(anchor) {
        if (!booruPop.visible)
            booruPop.opener = anchor === booruChip || anchor === shell ? input : anchor;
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
        defaultBooru: root.defaultBooru
        onPointerInsideChanged: if (visible) root.checkCardPointer()
        onEdited: (booru, match) => root.tagMatchEdited(booru, tag, match)
        onClosed: {
            cardLeaveTimer.stop();
            root.cardDismissed = true;
        }
    }

    function submit() {
        // Text set without keystrokes (accessibility, dictation) does not emit textEdited.
        if (input.text !== draft)
            onDraftEdited();
        // `{cat ~ }` -> `cat`: drop the empty slots an auto-closed group left behind.
        if (/[{}~]/.test(draft)) {
            const tidy = QuerySyntax.tidy(draft);
            if (tidy !== draft.trim()) {
                writeText(tidy);
                draft = tidy;
            }
        }
        let value = draft;
        if (showDates && /date:\S+\s*$/i.test(value)) {
            const absorbed = absorbDates(value + " ");
            if (absorbed !== value + " ")
                value = absorbed.trimEnd();
            writeText(value);
            draft = value;
        }
        if (showDates && datesInverted) {
            dismissed = true;
            booruPop.closeExplicit();
            datePop.openFor(dateButton);
            return;
        }
        // The booru menu stays: its switch and check marks search while it is open.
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
        queryEdited(draft, "");
        categoryTimer.restart();
        input.forceActiveFocus();
    }

    function sortIcon() {
        switch (draftSort) {
        case "Random": return "shuffle";
        case "Oldest": return "up";
        case "Highest score": return "star";
        default: return "sort";
        }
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

    // Opaque backing that fades in while the row floats over scrolled thumbnails.
    Rectangle {
        id: backing
        x: -8; y: -4
        width: parent.width + 16
        height: parent.height + 8
        radius: Theme.radiusToolbar
        color: "#1d222b"
        border.width: 1
        border.color: Theme.toolbarBorder
        opacity: root.floating ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.fadeMs } }
    }

    // ---- search row ----
    RowLayout {
        id: searchRow
        anchors.fill: parent
        visible: !root.selecting
        spacing: 8

        MenuButton {}

        IconButton {
            visible: root.showSaveSearch
            iconName: "saved"
            label: root.bookmarkLabel
            iconColor: root.saved ? Theme.blue : Theme.textMuted
            active: root.saved
            Accessible.checkable: true
            Accessible.checked: root.saved
            onClicked: root.bookmarkRequested()
        }

        Rectangle {
            id: shell
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            radius: Theme.radiusField + 3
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
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 4
                spacing: 2

                // The view's booru when it isn't the default: icon and name, then a hairline.
                // Not part of the query; a click opens the booru menu.
                Item {
                    id: booruChip
                    objectName: "booruChip"
                    visible: root.showBooruChip
                    Layout.alignment: Qt.AlignVCenter
                    Layout.rightMargin: 8
                    implicitWidth: booruChipRow.implicitWidth + 9
                    implicitHeight: 26
                    Accessible.role: Accessible.Button
                    Accessible.name: qsTr("Booru: %1").arg(root.booruEntry.name)
                    Accessible.onPressAction: root.openBooruMenu()
                    Row {
                        id: booruChipRow
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        BooruIcon {
                            anchors.verticalCenter: parent.verticalCenter
                            icon: root.booruEntry.icon || ""
                            name: root.booruEntry.name || ""
                        }
                        Text {
                            objectName: "booruChipName"
                            textFormat: Text.PlainText
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, Shell.compact ? 96 : 180)
                            elide: Text.ElideRight
                            text: root.booruEntry.name || ""
                            color: booruChipArea.containsMouse || booruPop.visible ? Theme.text : Theme.textMuted
                            font.pixelSize: Theme.fontSize
                            font.family: Theme.fontFamily
                        }
                    }
                    Rectangle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: 1
                        height: 18
                        color: Theme.fieldBorder
                    }
                    MouseArea {
                        id: booruChipArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onPressed: root.dismissed = true
                        onClicked: root.toggleBooruMenu(booruChip)
                    }
                }

                // A single-line TextEdit (not TextInput) so QueryHighlighter can color the query;
                // the Flickable scrolls it horizontally to keep the caret in view.
                Flickable {
                    id: inputFlick
                    Layout.fillWidth: true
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
                        onTextEdited: {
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
                                root.lastText = text;
                                // A search run again may tidy the text under an edit.
                                if (!tagCard.editing || QuerySyntax.tags(text).indexOf(tagCard.tag) < 0)
                                    root.dismissTagCard();
                            }
                        }
                        onPreeditTextChanged: root.dismissTagCard()
                        onActiveFocusChanged: if (activeFocus) root.dismissed = false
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
                            let group = null;
                            if (event.text === "{" && input.selectedText !== ""
                                    && (event.modifiers & ~Qt.ShiftModifier) === 0)
                                group = QuerySyntax.wrapGroup(input.text, input.selectionStart, input.selectionEnd);
                            else if (plain && event.text === "{")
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
                            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                       && root.suggestOpen && root.highlighted >= 0) {
                                root.insertSuggestion(root.suggestions[root.highlighted]);
                                event.accepted = true;
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                root.submit();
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
                    textFormat: Text.PlainText
                    objectName: "resultTotal"
                    visible: root.resultTotalLabel !== "" && !Shell.compact   // filters sheet on phones
                    Layout.alignment: Qt.AlignVCenter
                    Layout.rightMargin: 8
                    text: root.resultTotalLabel
                    color: Theme.textMuted
                    font.pixelSize: 12
                    font.family: Theme.fontFamily
                }

                // Tag blacklist: "Blacklist on" / "Blacklist off" (Explore).
                Rectangle {
                    id: blacklistButton
                    objectName: "blacklistPill"
                    visible: root.blacklistState !== "" && !Shell.compact   // filters sheet on phones
                    Layout.alignment: Qt.AlignVCenter
                    Layout.rightMargin: 4
                    implicitWidth: blacklistLabel.implicitWidth
                    implicitHeight: 26
                    radius: 7
                    color: blacklistArea.pressed ? Theme.buttonPressed : Theme.buttonHover
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: blacklistText.text
                    Accessible.onPressAction: root.blacklistToggleRequested()
                    Keys.onReturnPressed: root.blacklistToggleRequested()
                    Keys.onSpacePressed: root.blacklistToggleRequested()
                    // The eye sits as far from the left as from the top and bottom.
                    Row {
                        id: blacklistLabel
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: (blacklistButton.height - 14) / 2
                        rightPadding: 9
                        spacing: 6
                        Icon {
                            objectName: "blacklistIcon"
                            name: "eye"; size: 14
                            color: blacklistArea.containsMouse ? Theme.text : Theme.textMuted
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            id: blacklistText
                            textFormat: Text.PlainText
                            text: root.blacklistLabel
                            color: blacklistArea.containsMouse ? Theme.text : Theme.textMuted
                            font.pixelSize: 12
                            font.family: Theme.fontFamily
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                    MouseArea {
                        id: blacklistArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onPressed: root.dismissed = true
                        onClicked: root.blacklistToggleRequested()
                    }
                    FocusRing { baseRadius: 7; shown: blacklistButton.activeFocus }
                    ToolTip {
                        id: blacklistTip
                        visible: !Shell.compact && blacklistArea.containsMouse && !blacklistArea.pressed
                                 && root.blacklistTooltip !== ""
                        delay: 550
                        timeout: -1
                        padding: 0
                        margins: 8
                        contentItem: Text {
                            leftPadding: 12; rightPadding: 12; topPadding: 8; bottomPadding: 8
                            text: root.blacklistTooltip
                            textFormat: Text.StyledText
                            color: Theme.text
                            lineHeight: 1.25
                            font.pixelSize: 12
                            font.family: Theme.fontFamily
                        }
                        background: Rectangle {
                            radius: 8
                            color: "#f2181b21"
                            border.width: 1
                            border.color: Theme.popupBorder
                        }
                    }
                }

                // The boorus that failed this Multi-Booru search.
                Repeater {
                    model: root.multi && root.showBooruChoice ? root.boorus : []
                    delegate: Item {
                        id: failedBooru
                        required property var modelData
                        objectName: "failedBooru"
                        visible: (root.booruStates || []).some(s => s.id === modelData.id && s.state === "failed")
                        Layout.alignment: Qt.AlignVCenter
                        implicitWidth: 24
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

                // Embedded filters.
                IconButton {
                    id: booruButton
                    objectName: "booruButton"
                    visible: root.showBooruChoice && !Shell.compact
                    iconName: "layers"
                    label: qsTr("Multi-Booru (right-click for boorus)")
                    iconSize: 17
                    iconColor: root.multi ? Theme.blue : Theme.text
                    implicitWidth: 30; implicitHeight: 30
                    active: root.multi || booruPop.visible
                    focusPolicy: Qt.TabFocus
                    Accessible.checkable: true
                    Accessible.checked: root.multi
                    onPressed: root.dismissed = true
                    onClicked: root.multiToggled(!root.multi)
                    onPressAndHold: root.toggleBooruMenu(booruButton)
                    Keys.onDownPressed: root.toggleBooruMenu(booruButton)
                    Keys.onMenuPressed: root.toggleBooruMenu(booruButton)
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        onTapped: {
                            root.dismissed = true;
                            root.toggleBooruMenu(booruButton);
                        }
                    }
                }
                IconButton {
                    id: ratingButton
                    objectName: "ratingButton"
                    visible: root.showRating && !Shell.compact
                    iconName: "rating"
                    label: qsTr("Rating")
                    iconSize: 17
                    implicitWidth: 30; implicitHeight: 30
                    active: ratingPop.visible
                    focusPolicy: Qt.TabFocus
                    onPressed: root.dismissed = true
                    onClicked: ratingPop.toggle(ratingButton)
                    Badge { count: !root.safeLocked && root.draftRating.length > 1 ? root.draftRating.length : 0 }
                }
                IconButton {
                    id: dateButton
                    visible: root.showDates && !Shell.compact
                    iconName: "calendar"
                    label: root.dateCount ? qsTr("Posted: %1").arg(MediaLogic.postedSummary(root.draftFrom, root.draftTo).text)
                                          : qsTr("Posted date")
                    iconSize: 17
                    implicitWidth: 30; implicitHeight: 30
                    active: datePop.visible
                    focusPolicy: Qt.TabFocus
                    onClicked: {
                        root.today = MediaLogic.today();
                        datePop.toggle(dateButton);
                    }
                    Badge { count: root.dateCount }
                }
                IconButton {
                    id: sortButton
                    visible: !Shell.compact
                    iconName: root.sortIcon()
                    label: root.draftSort
                    iconSize: 17
                    implicitWidth: 30; implicitHeight: 30
                    active: sortPop.visible
                    focusPolicy: Qt.TabFocus
                    onClicked: sortPop.toggle(sortButton)
                }
                IconButton {
                    id: mediaButton
                    visible: root.showMedia && !Shell.compact
                    iconName: root.mediaIcon()
                    label: qsTr("Media type")
                    iconSize: 17
                    implicitWidth: 30; implicitHeight: 30
                    active: mediaPop.visible
                    focusPolicy: Qt.TabFocus
                    onClicked: mediaPop.toggle(mediaButton)
                    Badge { count: root.draftMedia.length > 1 ? root.draftMedia.length : 0 }
                }
                // Phone layout: every filter is in the filters sheet.
                IconButton {
                    id: filtersButton
                    visible: Shell.compact
                    iconName: "sliders"
                    label: qsTr("Filters")
                    implicitWidth: 40; implicitHeight: 38
                    active: filtersSheet.visible
                    onClicked: {
                        root.dismissed = true;
                        filtersSheet.open();
                    }
                }
            }
        }

        // Search: the pending state only changes the fill (no weight, padding or border change).
        Rectangle {
            id: searchButton
            // Phone layout: the keyboard's Enter and the filters sheet search; the button only
            // shows while there is something to apply.
            visible: !Shell.compact || root.dirty
            Layout.preferredWidth: 78
            Layout.preferredHeight: 38
            radius: Theme.radiusControl + 2
            border.width: 1
            border.color: root.dirty ? root.pendingFill : Theme.fieldBorder
            color: root.dirty ? (searchArea.containsMouse ? Qt.lighter(root.pendingFill, 1.12) : root.pendingFill)
                              : (searchArea.containsMouse ? Theme.buttonHover : Theme.buttonBg)
            activeFocusOnTab: true
            Accessible.role: Accessible.Button
            Accessible.onPressAction: root.submit()
            Accessible.name: qsTr("Search")
            Text {
                anchors.centerIn: parent
                text: qsTr("Search")
                color: root.dirty ? "#ffffff" : Theme.text
                font.pixelSize: Theme.fontSize
                font.weight: Font.Medium
                font.family: Theme.fontFamily
            }
            MouseArea {
                id: searchArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.submit()
            }
            Keys.onReturnPressed: root.submit()
            Keys.onSpacePressed: root.submit()
            FocusRing { baseRadius: 10; shown: searchButton.activeFocus }
        }

        Rectangle {
            visible: !Shell.compact
            Layout.preferredWidth: 1
            Layout.preferredHeight: 22
            color: Theme.separator
        }

        IconButton {
            id: optionsButton
            visible: !Shell.compact
            iconName: "sliders"
            label: qsTr("Gallery options")
            active: optionsPop.visible
            onClicked: optionsPop.toggle(optionsButton)
        }
    }

    FiltersSheet {
        id: filtersSheet
        row: root
    }

    // ---- selection bar ----
    RowLayout {
        id: selectionBar
        anchors.fill: parent
        visible: root.selecting
        spacing: 8

        IconButton {
            iconName: "x"
            label: qsTr("Exit selection")
            shortcut: "Esc"
            onClicked: root.exitSelection()
        }
        PbCheckBox {
            objectName: "selectAll"
            visible: !root.multi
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
        IconButton {
            id: bulkAlbumButton
            iconName: "book-image"
            label: qsTr("Add to album")
            onClicked: root.albumRequested(bulkAlbumButton)
        }
        IconButton {
            iconName: "heart"
            label: qsTr("Favorite / unfavorite")
            onClicked: root.favoriteRequested()
        }
        IconButton {
            iconName: "download"
            label: qsTr("Download originals")
            onClicked: root.downloadRequested()
        }
        IconButton {
            visible: root.removable
            iconName: "trash"
            label: qsTr("Remove from collection")
            shortcut: "Mod+Backspace"
            onClicked: root.removeRequested()
        }
        IconButton {
            id: moreButton
            visible: Shell.compact
            iconName: "ellipsis-vertical"
            label: qsTr("More")
            onClicked: root.moreRequested(moreButton)
        }
    }

    // ---- small helpers ----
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

    component PopoverTitle: Text {
        textFormat: Text.PlainText
        color: Theme.textMuted
        font.pixelSize: 12
        font.weight: Font.DemiBold
        font.family: Theme.fontFamily
    }

    // ---- filter popovers ----
    BooruMenu {
        id: booruPop
        boorus: root.boorus
        showSwitch: root.showBooruChoice
        current: root.booru
        multi: root.multi
        leftOut: root.leftOut
        states: root.booruStates
        onOpened: Layers.push(booruPop, function () { booruPop.closeExplicit(); })
        onClosed: Layers.remove(booruPop)
        onPicked: id => {
            if (id !== root.booru)
                root.booruPicked(id);
        }
        onMultiToggled: on => root.multiToggled(on)
        onLeftOutToggled: (id, leftOut) => root.leftOutToggled(id, leftOut)
        onRetried: id => root.booruRetried(id)
    }

    Popover {
        id: ratingPop
        onOpened: Layers.push(ratingPop, function () { ratingPop.closeExplicit(); })
        onClosed: Layers.remove(ratingPop)
        ColumnLayout {
            spacing: 2
            PopoverTitle { text: qsTr("Rating"); Layout.leftMargin: 4 }
            Repeater {
                model: root.ratingChoices
                delegate: Item {
                    id: ratingRow
                    required property string modelData
                    readonly property bool locked: root.safeLocked && modelData !== "General"
                    Layout.preferredWidth: 190
                    implicitHeight: ratingBox.implicitHeight
                    function effective() {
                        if (locked)
                            return false;
                        return root.draftRating.indexOf(modelData) >= 0;
                    }
                    PbCheckBox {
                        id: ratingBox
                        anchors.fill: parent
                        text: ratingRow.modelData
                        enabled: !ratingRow.locked
                        checked: ratingRow.effective()
                        onToggled: {
                            // Safe workspace: General can be added back to the view's filter, but
                            // not taken out (it is the only rating there is).
                            if (!root.safeLocked || root.draftRating.indexOf(ratingRow.modelData) < 0)
                                root.draftRating = root.toggleChoice(root.ratingChoices, root.draftRating,
                                                                     ratingRow.modelData);
                            checked = Qt.binding(function () { return ratingRow.effective(); });
                        }
                    }
                    HoverHandler { id: lockedHover; enabled: ratingRow.locked }
                    PbToolTip {
                        text: qsTr("Safe workspace")
                        visible: ratingRow.locked && lockedHover.hovered
                    }
                }
            }
        }
    }

    Popover {
        id: sortPop
        onOpened: Layers.push(sortPop, function () { sortPop.closeExplicit(); })
        onClosed: Layers.remove(sortPop)
        ColumnLayout {
            spacing: 2
            PopoverTitle { text: qsTr("Sorting"); Layout.leftMargin: 4 }
            Repeater {
                model: root.sorts
                delegate: RadioButton {
                    id: radio
                    required property string modelData
                    text: modelData
                    Layout.preferredWidth: 190
                    checked: root.draftSort === modelData
                    onClicked: root.draftSort = modelData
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

    Popover {
        id: mediaPop
        onOpened: Layers.push(mediaPop, function () { mediaPop.closeExplicit(); })
        onClosed: Layers.remove(mediaPop)
        ColumnLayout {
            spacing: 2
            PopoverTitle { text: qsTr("Media type"); Layout.leftMargin: 4 }
            Repeater {
                model: root.mediaChoices
                delegate: PbCheckBox {
                    required property string modelData
                    text: modelData
                    Layout.preferredWidth: 190
                    checked: root.draftMedia.indexOf(modelData) >= 0
                    onToggled: root.draftMedia = root.toggleChoice(root.mediaChoices, root.draftMedia, modelData)
                }
            }
        }
    }

    Popover {
        id: datePop
        onOpened: Layers.push(datePop, function () { datePop.closeExplicit(); })
        onClosed: Layers.remove(datePop)
        ColumnLayout {
            width: 264
            spacing: 8
            PopoverTitle { text: qsTr("Posted"); Layout.leftMargin: 4 }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                Repeater {
                    model: MediaLogic.datePresets(root.today)
                    delegate: Rectangle {
                        id: chip
                        required property var modelData
                        readonly property bool on: root.draftFrom === modelData.from && root.draftTo === modelData.to
                        width: chipText.implicitWidth + 20
                        height: 28
                        radius: 14
                        color: on ? Theme.popupActive : (chipArea.containsMouse ? Theme.popupHover : Theme.buttonBg)
                        border.width: 1
                        border.color: on ? Theme.accent : "transparent"
                        Accessible.role: Accessible.Button
                        Accessible.onPressAction: { root.draftFrom = modelData.from; root.draftTo = modelData.to; }
                        Accessible.name: modelData.label
                        Text {
                            id: chipText
                            textFormat: Text.PlainText
                            anchors.centerIn: parent
                            text: modelData.label
                            color: Theme.text
                            font.pixelSize: 12
                            font.family: Theme.fontFamily
                        }
                        MouseArea {
                            id: chipArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: { root.draftFrom = modelData.from; root.draftTo = modelData.to; }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text { text: qsTr("From"); color: Theme.textMuted; Layout.preferredWidth: 34
                       font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                PbTextField {
                    Layout.fillWidth: true
                    implicitHeight: 32
                    placeholderText: "YYYY-MM-DD"
                    text: root.draftFrom
                    error: text !== "" && !MediaLogic.isCivilDate(text)
                    Accessible.name: qsTr("From day")
                    onTextEdited: if (MediaLogic.isCivilDate(text) || text === "") root.draftFrom = text > root.today ? root.today : text
                    onAccepted: root.submit()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text { text: qsTr("To"); color: Theme.textMuted; Layout.preferredWidth: 34
                       font.pixelSize: Theme.fontSize; font.family: Theme.fontFamily }
                PbTextField {
                    Layout.fillWidth: true
                    implicitHeight: 32
                    placeholderText: "YYYY-MM-DD"
                    text: root.draftTo
                    error: text !== "" && !MediaLogic.isCivilDate(text)
                    Accessible.name: qsTr("To day")
                    onTextEdited: if (MediaLogic.isCivilDate(text) || text === "") root.draftTo = text > root.today ? root.today : text
                    onAccepted: root.submit()
                }
            }
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.datesInverted ? qsTr("From is after To.") : MediaLogic.postedSummary(root.draftFrom, root.draftTo).text
                color: root.datesInverted ? Theme.danger : Theme.textMuted
                wrapMode: Text.Wrap
                font.pixelSize: 12
                font.family: Theme.fontFamily
            }
            RowLayout {
                Layout.fillWidth: true
                PbButton {
                    visible: root.dateCount > 0
                    text: qsTr("Clear dates")
                    variant: "quiet"
                    implicitHeight: 30
                    onClicked: { root.draftFrom = ""; root.draftTo = ""; }
                }
                Item { Layout.fillWidth: true }
                PbButton {
                    text: qsTr("Search")
                    variant: "primary"
                    implicitHeight: 30
                    onClicked: root.submit()
                }
            }
        }
    }

    Popover {
        id: optionsPop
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
