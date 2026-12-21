# Search Bar and Filters Redesign Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the cluttered search row with one navigation pill and one search pill that shows only pinned filters, plus a compact filter list with the controls in its rows.

**Architecture:** `SearchRow.qml` stays the owner of the draft state and of every signal the pages use. Its row layout is rebuilt, and the new parts are separate QML components in `src/app/qml/explore/`. The booru menu's and the date popover's contents are first extracted into reusable components, so the filter list and the old popovers (still used by the compact sheet) share them. The animated order icon is a C++ painted item driven by one `progress` property.

**Tech Stack:** Qt 6 (QML, Qt Quick Controls Basic, QQuickPaintedItem), C++20, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-22-search-bar-filters-design.md`. Reference mockup with the animation code: `docs/superpowers/specs/2026-12-22-search-bar-filters-mockup.html` (open in a browser; where the two differ, the spec wins).

## Global Constraints

- Work in a git worktree on its own branch off `native` (`superpowers:using-git-worktrees`); merge back when done. Other agents work in the shared checkout: never edit or revert their files.
- Build and test: `cmake --preset dev && cmake --build --preset dev && ctest --preset dev`. The dev preset has `-Werror`. `clang-format` is not installed; match the surrounding style by hand. New `.qml`, `.cpp`, `.h`, `.svg` and `tests/tst_*.cpp` files are picked up by globs (re-run `cmake --preset dev` after adding one).
- Do not verify with screenshots or by driving the app. Verify with tests and `tools/dev/reload`; the owner checks the look.
- `src/app/qml/explore/SearchRow.qml` uses 4-space indentation; keep it. Every `Text` showing data sets `textFormat: Text.PlainText`.
- `SearchRow` keeps every public property and signal it has today (list in the file's header comment and lines 56 to 158). Pages change only where a task says so.
- No "·" separators in UI text. Bar items never contain text.
- Filters stage: Rating, Media and Posted wait for Search. Order, Booru and Blacklist apply at once.
- Fixed filter order everywhere: `rating`, `media`, `posted`, `order`, `booru`, `blacklist` (these six strings are the filter keys).
- Every animation runs through `Motion.ms(n)` (Task 1), which returns 0 under the system's reduced-motion setting. Easing is `Easing.OutQuint` unless a task says otherwise. An animation must end exactly at the resting layout.
- Sizes from the spec: both pills 38 px high; buttons and bar items 30 px high; bar item side padding 7 px; rating dots in the bar 7 px, 3 px apart, 5 px after the shield; 4 px between the filter button and the search button; 6 px between the navigation pill and the search pill; list rows 34 px, 10 px radius; list padding 16 px from the panel edge to the icons on all four sides; pin button 28 px rounded square, 3 px inside the row; query never narrower than 120 px.
- Controls keep at least 3:1 contrast against their background in every state (the mockup's unpinned pin and excluded dots are too faint; use `Theme.textMuted` for the unpinned pin and a 1.5 px ring in the dot's color at 75% over the background for excluded dots).
- QML never builds post keys or URLs; booru icons only through `BooruIcon` (`image://booru/<id>`).
- Commit after each task with only that task's files. End commit messages with `Co-Authored-By: Claude Fable 5.2 <noreply@anthropic.com>`.

## Review Focus

1. **A pinned filter the page does not have** (Posted pinned, then Favorites opened): no item, no gap, not counted, no warning. Test in Task 4.
2. **A stored pins value that is not what we wrote** (a string, unknown keys, duplicates, wrong order): reads as the known keys in the fixed order; never crashes. Test in Task 1.
3. **A window too narrow for the bar** (wide sidebar): the query keeps 120 px; the count hides first, then all pinned items together, and the badge then counts every changed filter. Test in Task 5.
4. **Search pressed with From after To while the filter list is closed or Posted is not pinned**: today's `submit()` opens `datePop` at `dateButton`, which no longer exists. It must open the filter list with the Posted section open (or the Posted item's popover when pinned) and not search. Test in Task 7.
5. **The booru choice disappearing while its section or menu is open** (a booru is switched off elsewhere, `showBooruChoice` turns false): the section closes and the row goes without leaving an empty box or a stuck open state. Test in Task 6.

---

## File Structure

New files:

| File | Responsibility |
|---|---|
| `src/app/motion.h`, `motion.cpp` | `Motion` QML singleton: `reduced`, `ms(int)` |
| `src/app/orderglyph.h`, `orderglyph.cpp` | Order icon animation: pure frame function and `OrderGlyph` painted item |
| `src/app/qml/explore/BooruList.qml` | The Multi-Booru switch and booru rows (was inside `BooruMenu`) |
| `src/app/qml/explore/PostedEditor.qml` | Quick ranges, From, To and summary (was inside `datePop`) |
| `src/app/qml/explore/RatingDots.qml` | Four rating dots; display-only or interactive |
| `src/app/qml/explore/MediaToggles.qml` | Three media icons; display-only or interactive |
| `src/app/qml/explore/OrderChoices.qml` | One icon per order, single choice |
| `src/app/qml/explore/OrderIcon.qml` | Current order icon; shows `OrderGlyph` during a change |
| `src/app/qml/explore/BarItem.qml` | A pinned filter's item in the search pill |
| `src/app/qml/explore/FilterList.qml` | The filter list popover |
| `src/app/qml/explore/FilterListRow.qml` | One row: icon, name, control slot, pin, optional section |
| `src/app/icons/chevron-down.svg`, `eye-off.svg`, `clock-plus.svg` | Lucide icons, same file format as `src/app/icons/sort.svg` |
| `tests/tst_searchbar.cpp` | Tests for the bar, the items and the list |
| `tests/tst_orderglyph.cpp` | Tests for the order icon frames |

Modified: `src/app/prefs.h`, `prefs.cpp`, `src/app/qml/shell/NavPill.qml`, `shell/Shell.qml`, `AppShell.qml`, `Main.qml`, `explore/SearchRow.qml`, `explore/BooruMenu.qml`, `explore/FiltersSheet.qml`, `components/Popover.qml`, `pages/ExplorePage.qml`, `collections/CollectionView.qml`, `tests/tst_prefs.cpp`, `tests/tst_evenpadding.cpp`, `tests/tst_boorumenu.cpp`, `docs/NATIVE-PLAN.md`. Deleted: `src/app/qml/shell/SidebarToggle.qml`.

`tests/tst_searchbar.cpp` loads the real QML module: add to `tests/CMakeLists.txt`, next to the other such lines:

```cmake
# Loads the real Panbooru QML module (search bar and filter list).
target_link_libraries(tst_searchbar PRIVATE panbooru_appplugin Qt6::Quick)
```

Copy its helpers (`window(body)`, `one(root, name)`, `insets(inner, outer)`, engine and `AppContext` setup) from `tests/tst_evenpadding.cpp`, and `click`, `centerOf` from `tests/tst_boorumenu.cpp`. `initTestCase` and `cleanup` call `QSettings().clear()`. A row under test is created as:

```qml
SearchRow { id: r; objectName: "row"; x: 10; y: 10; width: 860; defaultBooru: "gelbooru"; booru: "gelbooru" }
```

---

### Task 1: `Prefs.searchPins` and `Motion`

**Files:**
- Modify: `src/app/prefs.h`, `src/app/prefs.cpp`
- Create: `src/app/motion.h`, `src/app/motion.cpp`
- Test: `tests/tst_prefs.cpp`

**Interfaces:**
- Produces: `Prefs.searchPins` (`QStringList`, read/write, `searchPinsChanged()`), stored under `"panbooru-search-pins"`, default `{"rating", "order"}`. Reading and writing both normalise: only the six filter keys, no duplicates, in the fixed order. `Prefs::kSearchFilterKeys` (static `QStringList`: rating, media, posted, order, booru, blacklist).
- Produces: `Motion` QML singleton (`QML_ELEMENT`, `QML_SINGLETON`, default-constructible, in namespace-free style like `Prefs`): `Q_PROPERTY(bool reduced READ reduced CONSTANT)` from `panbooru::app::systemReducedMotion()`, `Q_INVOKABLE int ms(int duration) const` returning 0 when `reduced`, and a settable `Q_PROPERTY(bool forceReduced ...)` that tests use (`reduced` is then true; make `reduced` NOTIFY `reducedChanged`).

- [ ] **Step 1: Write the failing tests** in `tests/tst_prefs.cpp`

```cpp
void searchPins()
{
    Prefs prefs;
    QCOMPARE(prefs.searchPins(), QStringList({"rating", "order"}));
    QSignalSpy spy(&prefs, &Prefs::searchPinsChanged);
    prefs.setSearchPins({"blacklist", "nonsense", "media", "media"});
    QCOMPARE(prefs.searchPins(), QStringList({"media", "blacklist"}));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(QSettings().value("panbooru-search-pins").toStringList(), QStringList({"media", "blacklist"}));
    prefs.setSearchPins({});
    QCOMPARE(prefs.searchPins(), QStringList());   // empty is a choice, not "use the default"
}

void searchPinsSurviveBadStoredValues()
{
    Prefs prefs;
    QSettings().setValue("panbooru-search-pins", QStringLiteral("order"));
    QCOMPARE(prefs.searchPins(), QStringList({"order"}));
    QSettings().setValue("panbooru-search-pins", 42);
    QCOMPARE(prefs.searchPins(), QStringList());
    QSettings().remove("panbooru-search-pins");
    QCOMPARE(prefs.searchPins(), QStringList({"rating", "order"}));
}

void motionOffWhenReduced()
{
    Motion motion;
    motion.setForceReduced(true);
    QVERIFY(motion.reduced());
    QCOMPARE(motion.ms(260), 0);
    motion.setForceReduced(false);
    QCOMPARE(motion.ms(260), panbooru::app::systemReducedMotion() ? 0 : 260);
}
```

- [ ] **Step 2: Run** `cmake --build --preset dev --target tst_prefs` — expected: does not compile (`searchPins`, `Motion` unknown).
- [ ] **Step 3: Implement** the property in `Prefs` (add it to the class comment's list too; `setSearchPins` emits `changed("panbooru-search-pins")` and `searchPinsChanged()` only when the normalised value differs) and the `Motion` class.
- [ ] **Step 4: Run** `ctest --preset dev -R '^prefs$'` — expected: PASS.
- [ ] **Step 5: Commit** — `Prefs: pinned search filters; Motion singleton for reduced motion`

---

### Task 2: One navigation pill

**Files:**
- Modify: `src/app/qml/shell/NavPill.qml`, `src/app/qml/shell/Shell.qml` (lines 17 to 25), `src/app/qml/AppShell.qml` (lines 170 to 180)
- Delete: `src/app/qml/shell/SidebarToggle.qml`
- Test: `tests/tst_evenpadding.cpp` (`navPill`, `sidebarToggle`)

**Interfaces:**
- Produces: `NavPill` holds, in a `Row` 4 px from every edge, three 30 px `IconButton`s with `cornerRadius: 15`: `sidebarToggle` (hidden when `Shell.compact`; icon `panel-left`, label and shortcut as in today's `SidebarToggle.qml`), `navBack`, `navForward` (unchanged). Object names are unchanged.
- Produces: `Shell.navPillWidth` = `compact ? 68 : 98`; `Shell.navPillX` = `0`; `Shell.navInset` = `navPill ? navPillWidth + 6 : 0`.

- [ ] **Step 1: Change the tests.** In `navPill()`: `QCOMPARE(pill->width(), 98.0)`; each of the three buttons is 30 by 30; `insets(toggle, pill)` left, top, bottom are 4; `insets(forward, pill)` right is 4; back's left edge equals toggle's right edge. Replace `sidebarToggle()`'s QML with the same `NavPill` and keep its click assertions (the sidebar flips twice). Add `navInsetLeavesSixPixels()`: `Shell.navInset - Shell.navPillWidth == 6`.
- [ ] **Step 2: Run** `ctest --preset dev -R '^evenpadding$'` — expected: FAIL (width 76, no `sidebarToggle` in the pill).
- [ ] **Step 3: Implement.** In `AppShell.qml` remove the `SidebarToggle` element; `NavPill` keeps `x: 26 + Shell.navPillX; y: 13` and its `visible` binding.
- [ ] **Step 4: Check the other pages.** `rg -n "navInset|navPillX|navPillWidth" src tests` — every use still makes sense with the new values (pages only read `navInset`). Run `ctest --preset dev -R 'evenpadding|sidebarrows'` — expected: PASS.
- [ ] **Step 5: Commit** — `Shell: sidebar toggle joins the back/forward pill, 6 px before the page row`

---

### Task 3: Extract `BooruList` and `PostedEditor` (no behaviour change)

**Files:**
- Create: `src/app/qml/explore/BooruList.qml`, `src/app/qml/explore/PostedEditor.qml`
- Modify: `src/app/qml/explore/BooruMenu.qml`, `src/app/qml/explore/SearchRow.qml` (the `datePop` block, lines 1362 to 1466)
- Test: `tests/tst_boorumenu.cpp` (unchanged; it is the proof)

**Interfaces:**
- Produces `BooruList` (root: `ColumnLayout`, takes keyboard focus): properties `boorus`, `showSwitch`, `current`, `multi`, `leftOut`, `states`, `currentIndex`, `retryChosen`; signals `picked(string id)`, `multiToggled(bool on)`, `leftOutToggled(string id, bool leftOut)`, `retried(string id)`; functions `resetCurrent()` (what `BooruMenu.onAboutToShow` does today), `activate(int index)`. It contains everything inside `BooruMenu`'s `ColumnLayout` today, including the `Keys.onPressed` handler and all object names (`multiRow`, `multiSwitch`, `multiSeparator`, `booruRow`, `booruCheck`, `booruName`, `booruCount`, `booruFailed`, `booruRetry`).
- Produces `PostedEditor` (root: `ColumnLayout`, `width` set by the user): `required property Item row` (the `SearchRow`); property `bool showSearch: true` (the Clear dates / Search button row) and `bool showTitle: true`. It reads and writes `row.draftFrom`, `row.draftTo`, `row.today`, calls `row.submit()`.
- `BooruMenu` keeps its whole public interface (properties, signals, `objectName: "booruMenu"`, `currentIndex`, `retryChosen`) by aliasing or forwarding to its one `BooruList` child; picking a booru with `multi` off still closes the menu.

- [ ] **Step 1: Run the baseline** `ctest --preset dev -R '^boorumenu$'` — expected: PASS (note the count of passed functions).
- [ ] **Step 2: Move the content** into the two new files and make `BooruMenu` and `datePop` use them.
- [ ] **Step 3: Run** `ctest --preset dev -R 'boorumenu|evenpadding'` — expected: PASS with the same count; no test was edited.
- [ ] **Step 4: Commit** — `Search row: booru list and posted editor as components of their own`

---

### Task 4: Filter state in `SearchRow`

Only state and functions; the visible row does not change in this task.

**Files:**
- Modify: `src/app/qml/explore/SearchRow.qml` (property block, `submit()`, `openFilter`)
- Create: `tests/tst_searchbar.cpp`; modify `tests/CMakeLists.txt` (the line in "File Structure")

**Interfaces — Produces (all on `SearchRow`'s root):**
- `property bool safeWorkspace: Workspace.safeMode` (tests set it); `safeLocked` becomes `showRating && safeWorkspace`.
- `readonly property var filterKeys`: the keys this page has, in the fixed order: `rating` when `showRating && !safeWorkspace`; `media` when `showMedia`; `posted` when `showDates`; `order` always; `booru` when `showBooruChoice || showBooruChip`; `blacklist` when `blacklistState !== ""`.
- `function filterChanged(key): bool` — rating: `draftRating.length < 4`; media: `draftMedia.length < 3`; posted: `dateCount > 0`; order: `draftSort !== sorts[0]`; booru: `multi || showBooruChip`; blacklist: `blacklistState === "off"`.
- `readonly property bool barRoomy: true` for now (Task 5 binds it to the width rule).
- `readonly property var barKeys`: `filterKeys` filtered to `Prefs.searchPins`, or `[]` when `Shell.compact || !barRoomy`.
- `readonly property int badgeCount`: number of `filterKeys` that are changed and not in `barKeys`.
- `function togglePin(key)`: adds or removes `key` in `Prefs.searchPins`.
- `function pickOrder(name)`: sets `draftSort = name`, then `submit()`.
- `function showGeneral()`: `draftRating = listed(ratingChoices, draftRating.concat(["General"]))`, then `submit()`.
- `function filterValue(key): string` — words for tooltips: rating "All" or the names joined with ", "; media "All" or names (`Images`, `Animated`, `Videos`); posted `MediaLogic.postedSummary(draftFrom, draftTo).text` or "Any time"; order `orderName(draftSort)`; booru "Multi-Booru" or `booruEntry.name`; blacklist "On" / "Off".
- `function orderName(sort)`: "Highest score" reads "Top score"; the others unchanged. `function orderIcon(sort)`: Newest `sort`, Oldest `up`, Highest score `star`, Random `shuffle`, Date added `clock-plus`. `sortIcon()` becomes `orderIcon(draftSort)`.
- `function mediaName(choice)`: "Animated images" reads "Animated"; the others unchanged.

- [ ] **Step 1: Write the failing tests** in `tests/tst_searchbar.cpp` (set properties with `row->setProperty`, read with `row->property`, call with `QMetaObject::invokeMethod`):

```cpp
void filterKeysFollowThePage()        // default row: rating, media, posted, order
                                      // showDates:false, showMedia:false -> rating, order
                                      // blacklistState:"on" adds blacklist last
                                      // boorus: two entries adds booru before blacklist
void ratingHiddenInSafeWorkspace()    // safeWorkspace:true -> no "rating" in filterKeys or barKeys;
                                      // draftRating ["Explicit"] -> badgeCount == 0
void barKeysArePinsThePageHas()       // Prefs.searchPins ["posted","order"], showDates:false -> ["order"]
void badgeCountsChangedUnpinned()     // pins ["rating","order"]; draftMedia ["Videos"], draftFrom "2026-01-01"
                                      // -> 2; draftRating ["General"] keeps it at 2 (pinned)
void pinTogglesAndPersists()          // togglePin("media") -> Prefs.searchPins ["rating","media","order"];
                                      // again -> ["rating","order"]; a second row sees the same barKeys
void orderPickSubmitsTheWholeDraft()  // draftMedia ["Videos"]; QSignalSpy on search(QString,QVariant);
                                      // pickOrder("Oldest") -> one emission, filters.sort == "Oldest",
                                      // filters.media == ["Videos"]
void showGeneralAddsAndSearches()     // draftRating ["Explicit"]; showGeneral() -> one search with
                                      // rating ["General","Explicit"]
void namesInWords()                   // orderName("Highest score") == "Top score";
                                      // mediaName("Animated images") == "Animated";
                                      // filterValue("rating") == "All" by default
```

- [ ] **Step 2: Run** `cmake --preset dev && cmake --build --preset dev --target tst_searchbar && ctest --preset dev -R '^searchbar$'` — expected: FAIL (properties undefined).
- [ ] **Step 3: Implement** the properties and functions.
- [ ] **Step 4: Run** `ctest --preset dev -R 'searchbar|boorumenu'` — expected: PASS.
- [ ] **Step 5: Commit** — `Search row: filter keys, pins, badge count and at-once order pick`

---

### Task 5: Filter controls and the new bar

**Files:**
- Create: `RatingDots.qml`, `MediaToggles.qml`, `OrderChoices.qml`, `OrderIcon.qml`, `BarItem.qml` (all in `src/app/qml/explore/`), `src/app/icons/eye-off.svg`, `chevron-down.svg`, `clock-plus.svg`
- Modify: `src/app/qml/explore/SearchRow.qml` (lines 598 to 1116 and 1123 to 1195), `src/app/qml/explore/FiltersSheet.qml`
- Test: `tests/tst_searchbar.cpp`, `tests/tst_evenpadding.cpp`, `tests/tst_boorumenu.cpp`

**Interfaces — Produces:**
- `RatingDots`: `property var selected` (names), `property bool interactive: false`, `property int dot` (7 in the bar, 16 in the list), `property int gap` (3 in the bar, 12 in the list), `readonly property string hoveredName` ("" when none; follows hover and keyboard focus), `signal toggled(string choice)`. Colors, in order: `Theme.green`, `Theme.yellow`, `"#e8935a"`, `Theme.red`. Included: filled. Excluded: transparent with a 1.5 px ring. Each dot: `objectName: "ratingDot"`, `Accessible.role: Accessible.CheckBox`, `Accessible.name` the rating, `Accessible.checked`. When `interactive`, each dot's hit area is `dot + gap` wide and as high as the control's parent row, so neighbours touch and the split lies exactly halfway between two dots; the drawing does not change. Fill and ring fade over `Motion.ms(120)`.
- `MediaToggles`: the same contract with `selected` from `["Images", "Animated images", "Videos"]`, icons `image`, `play`, `film`; `property int iconSize` (15 in the bar, 17 in the list); included `Theme.text`, excluded `Theme.textFaint` raised to 3:1; `objectName: "mediaToggle"`; in the list each toggle is a 28 px rounded square (radius 7) that is filled (`Theme.popupActive`) when included.
- `OrderChoices`: `property var sorts`, `property string current`, `readonly property string hoveredName`, `signal picked(string sort)`; one 28 px rounded square per sort with `row.orderIcon(sort)`, `objectName: "orderChoice"`, `Accessible.role: Accessible.RadioButton`; contiguous full-height hit areas as above. `required property Item row`.
- `OrderIcon`: `property string iconName`, `property int size: 17`, `property color color`. In this task it is only an `Icon`; Task 8 adds the animation without changing the interface.
- `BarItem`: `required property string key`, `required property Item row` (the `SearchRow`), `property bool open` (its popover is open), `signal activated()`. Height 30, radius 15, left and right padding 7, `implicitWidth` = content + 14 with a minimum of 30 (so an icon-only item is a circle). Look: changed (`row.filterChanged(key)`) fill `"#232b39"` with a 1 px `"#46557a"` border; `open` fill `Theme.popupActive`; hover `Theme.buttonHover`. `objectName: "barItem_" + key`. `activeFocusOnTab: true`, Space and Enter activate, `FocusRing`. `PbToolTip` text `"<Name>: " + row.filterValue(key)`; for `blacklist` the rich `ToolTip` moved from today's `blacklistButton` (lines 913 to 936). Content by key: rating `Icon rating` 16 px + `RatingDots` (5 px after the icon); media `MediaToggles` (gap 6); posted `Icon calendar`, `Theme.blue` when changed; order `OrderIcon`; booru `Icon layers` (`Theme.blue` when `row.multi`) or `BooruIcon` of `row.booruEntry` when `row.showBooruChip`; blacklist `Icon eye`, or `eye-off` when `row.blacklistState === "off"`.
- In `SearchRow`: object names `searchPill` (the `Rectangle` `shell`), `filterButton`, `filterBadge`, `searchButton`, `resultTotal` (kept), `failedBooru` (kept), `selectionPill`. `barRoomy` gets its real binding. Popovers `ratingItemPop`, `mediaItemPop`, `orderItemPop`, `postedItemPop` for the bar items; `function openItem(key)`.

**Bar layout** (replaces the `RowLayout` `searchRow` and its children; desktop and compact share it):

1. `MenuButton {}` stays first (compact only, as today).
2. `shell`: `Layout.fillWidth`, height 38, `radius: 19`, `Theme.fieldBg`, 1 px border (`Theme.focus` while the input has focus, else `Theme.fieldBorder`). Inner `RowLayout`: left margin 4, right margin 4, spacing 2.
3. Inside, in order: save-search `IconButton` (30 px, `cornerRadius: 15`, visible when `showSaveSearch`; when hidden the query starts 14 px from the pill's edge); `inputFlick` with `Layout.minimumWidth: 120`; `resultTotal` text; failed boorus `Repeater`; a `Repeater` over `root.filterKeys` of `BarItem` with `visible: root.barKeys.indexOf(key) >= 0`; `filterButton` (`IconButton`, 30 px circle, icon `sliders` 17 px, `active` while the list or the sheet is open, label "Filters") with a `Badge { objectName: "filterBadge"; count: root.badgeCount }`; a 4 px spacer; `searchButton` (30 px circle, icon `search` 16 px, label "Search"; fill `root.pendingFill` and white icon while `root.dirty`; `visible: !Shell.compact || root.dirty`; click, Space and Enter call `root.submit()`).
4. Removed: the outer save-search button, `booruChip`, `blacklistButton`, the five filter `IconButton`s, the text Search button, the separator, `optionsButton`, and the `backing` rectangle (`floating` stays as an unused property so pages need no change).
5. **Width rule.** `resultTotal` is visible when its label is not empty, not compact, and the pill is wide enough for: 120 + count + pinned items + fixed buttons. `barRoomy` is true when the pill is wide enough for 120 + pinned items + fixed buttons (without the count). Compute both from the items' `implicitWidth`s, not from their current visibility, so the rule cannot oscillate.
6. **Clicks.** `BarItem.activated`: rating, media, order and posted open their item popover anchored to the item; booru calls `toggleBooruMenu(item)`; blacklist emits `blacklistToggleRequested()`. In compact, `filterButton` opens `filtersSheet` as today; on desktop it does nothing yet (Task 6).
7. **Item popovers.** `ratingItemPop` and `mediaItemPop`: a title row (`PopoverTitle` whose text is the control's `hoveredName` or "Rating" / "Media", and a quiet "Reset" `PbButton` at the right, visible while the filter is changed, which selects all) over the interactive control. They stay open when the filter returns to its default. `orderItemPop`: today's `sortPop` list with `orderName()` words; a pick calls `pickOrder` and closes. `postedItemPop`: `PostedEditor { width: 264 }`. Each pushes and removes itself on `Layers` as the old popovers do.
8. **Toggle rule in a safe workspace** does not apply any more (Rating has no control there); delete the locked-row code with `ratingPop`'s old content, and make `ratingPop`, `mediaPop` (compact sheet) use the new controls with a 190 px wide layout. `FiltersSheet`: the Rating row's `visible` becomes `root.row.filterKeys.indexOf("rating") >= 0`; the Media row's value uses `mediaName`; the Sort row's value uses `orderName`. `optionsPop` stays, for the sheet only.
9. **Selection bar**: wrap the `selectionBar` `RowLayout` in a `Rectangle { objectName: "selectionPill" }` that fills the row, 38 px high, `radius: 19`, color `"#1d222b"`, 1 px `Theme.toolbarBorder` border, with 4 px left and right margins inside; its controls are unchanged.
10. `implicitHeight` stays 44 and the pill is centred in it, so page geometry (`headerHeight`) does not change.

- [ ] **Step 1: Add the icons.** Copy `eye-off`, `chevron-down` and `clock-plus` from Lucide (https://lucide.dev/icons/) in the format of `src/app/icons/sort.svg` (24 px, `stroke="#ffffff"`, width 2, tab-indented paths).
- [ ] **Step 2: Write the failing tests** in `tests/tst_searchbar.cpp`:

```cpp
void barShowsOnlyPinnedItems()     // default pins: barItem_rating and barItem_order visible,
                                   // barItem_media and barItem_posted not; no blacklistPill,
                                   // booruButton, ratingButton or booruChip objects exist
void iconOnlyItemIsACircle()       // barItem_order: width 30, height 30
void ratingItemGeometry()          // four ratingDot items 7x7, 3 px between neighbours,
                                   // first dot 5 px right of the shield icon, item height 30
void dotsKeepTheirPlaces()         // draftRating ["General"]: the four dots' x are the same as with
                                   // all four selected
void badgeShowsUnpinnedChanges()   // draftMedia ["Videos"] -> filterBadge visible, count 1
void searchButtonStates()          // not dirty: color is not pendingFill; draft "x" -> pendingFill;
                                   // click -> one search emission; 4 px between filterButton's right
                                   // edge and searchButton's left edge
void blacklistItemTogglesAtOnce()  // pins + "blacklist", blacklistState "on": click -> one
                                   // blacklistToggleRequested; no popover opened
void ratingPopoverStaysOpen()      // click barItem_rating -> ratingItemPop opened; click a dot twice
                                   // (off, on) -> still opened; "Reset" not visible when all are on
void lastRatingOffSelectsAll()     // with only General on, click General -> draftRating has all four
void narrowBarHidesCountThenItems()// resultTotal 42; width 860: count and items visible;
                                   // shrink until the query would pass below 120: count hidden first,
                                   // items still visible; shrink further: barKeys == [] and
                                   // badgeCount counts a changed pinned filter; the query item's
                                   // width never < 120 at any step (step the width down by 10)
void compactHasNoItems()           // with Shell.compact (window width 500, Shell.window set as in
                                   // tst_evenpadding's sidebarToggle test): barKeys == [],
                                   // filterButton visible, searchButton hidden until dirty
void selectionBarSitsInAPill()     // selecting:true -> selectionPill visible, height 38, radius 19
void controlsNameThemselves()      // every ratingDot, mediaToggle and barItem has a non-empty
                                   // accessible name (QQuickAccessibleAttached::name)
```

In `tests/tst_evenpadding.cpp` replace `blacklistPillEvenPadding` with `searchPillEvenPadding`: the save-search button, the filter button and the search button are each 4 px from the pill's top and bottom; save-search 4 px from its left edge; search 4 px from its right edge.

In `tests/tst_boorumenu.cpp` update the tests that used removed objects: the booru entry point is `barItem_booru` (pin it in the test with `QSettings().setValue("panbooru-search-pins", QStringList{"booru"})` before creating the row). `hiddenWithOneBooru`, `multiKeepsTheIconWithOneBooru`: assert on `barItem_booru`'s visibility. `defaultShowsNoName`, `otherBooruShowsIconAndName`, `multiHidesTheFieldsBooru`: the item shows the layers icon on the default booru, the booru's own icon on another one (no name in the bar; assert the tooltip text is "Booru: Safebooru"), blue layers with `multi`. `layersIconToggles`: a click on the item opens the menu (it no longer toggles Multi-Booru; the switch in the menu does); delete the right-click and press-and-hold parts. `escapeReturnsToTheField`, `escapeFromTheFieldReturnsToTheQuery`, `pressOutsideOnlyEndsTheEdit`: use `barItem_booru` as the opener. `failedBoorusStandLeftOfTheLayersIcon`: failed boorus stand left of the first bar item, or of `filterButton` when nothing is pinned. The page-level tests (`exploreSearchesThePickedBoorus`, `exploreTogglesMultiBooru`, `exploreWithoutAnyBooruLeft`): same substitutions.

- [ ] **Step 3: Run** `ctest --preset dev -R 'searchbar|evenpadding|boorumenu'` — expected: FAIL on the new and changed tests.
- [ ] **Step 4: Implement** the components and the layout. Update `SearchRow.qml`'s header comment to describe the new row.
- [ ] **Step 5: Run** `ctest --preset dev` — expected: all PASS.
- [ ] **Step 6: Commit** — `Search row: one pill with pinned filter items, a filter button and an icon search button`

---

### Task 6: The filter list

**Files:**
- Create: `src/app/qml/explore/FilterList.qml`, `src/app/qml/explore/FilterListRow.qml`
- Modify: `src/app/qml/explore/SearchRow.qml` (instantiate it; `filterButton` click; `menuOpen`; `closePopovers`)
- Test: `tests/tst_searchbar.cpp`

**Interfaces:**
- Consumes: `row.filterKeys`, `filterChanged`, `togglePin`, `pickOrder`, `orderName`, `mediaName`, `filterValue`, `toggleChoice`, the draft properties, `RatingDots`, `MediaToggles`, `OrderChoices`, `BooruList`, `PostedEditor`, `Prefs.searchPins`.
- Produces `FilterList` (a `Popover`, `objectName: "filterList"`): `required property Item row`; `property string openSection` ("" | "posted" | "booru"); `function openWith(anchor, section)` (opens, or switches the section when already open); `padding: 6`. Opens under `filterButton` with its right edge on the search pill's right edge. Content width 292 (panel 304).
- Produces `FilterListRow` (`objectName: "filterRow_" + key`): `required property string key`, `required property Item row`, `property string icon`, `property string name`, `property string hoverName` (shown instead of `name` when not empty), `default property alias control` (right-aligned before the pin), `property bool expandable`, `property bool open`, `property Component section`, `signal activated()` (click anywhere except the pin and interactive controls; Space and Enter). Children: `filterRowHeader` (the 34 px part), `filterRowName` (the `Text`), `filterPin` (the pin button), `filterSection` (the open part).

**Layout rules:**
- Header: 34 px high, radius 10, hover and keyboard-current fill `Theme.popupHover`. Icon 17 px, its left edge 10 px inside the row (10 + 6 padding = 16 from the panel edge; the first row's icon is also 16 from the panel top: add 1.5 px top and bottom padding to the content column so that (34 − 17) / 2 + 6 + 1.5 = 16). Name 10 px after the icon, `Theme.text`, `Theme.fontSize`. The icon is `Theme.blue` when the filter is changed. The Order row's icon is always `sort`.
- Pin: 28 px square, radius 7, 3 px from the row's top, right and bottom; icon `pin` 14 px (so it is 7 + 3 + 6 = 16 px from the panel's right edge), `Theme.blue` when pinned, else `Theme.textMuted`; hover fill `Theme.buttonHover`; `PbToolTip` "Keep in the search bar" / "Remove from the search bar"; `Accessible.checkable`, `Accessible.checked`; click calls `row.togglePin(key)`.
- Controls: Rating `RatingDots { interactive: true; dot: 16; gap: 12 }`; Media `MediaToggles { interactive: true }`; Order `OrderChoices` (`onPicked: row.pickOrder(sort)`; the list stays open); Posted: value text (`row.filterValue("posted")`, `Theme.textMuted`) and `chevron-down` (rotated 180° when open); Booru: `BooruIcon` + name (or "Multi-Booru" with the blue layers icon) and the chevron; Blacklist: `PbSwitch` (checked when `blacklistState === "on"`; the row's `activated` and the switch both emit `row.blacklistToggleRequested()`; never set `checked` locally). The rows' `hoverName` binds to their control's `hoveredName` (mapped through `orderName` / `mediaName`).
- Sections: Posted holds `PostedEditor { showTitle: false; showSearch: false }` plus a quiet "Clear dates" button while `dateCount > 0`; Booru holds `BooruList` bound to the row's booru properties and forwarding its four signals (a pick with `multi` off closes the list). An open row is drawn as one box: fill `"#262c38"`, 1 px `Theme.popupBorder` border, radius 10, around header and section, no line between them, 6 px of space above and below the box, section content 10 px inside the box. The header's position inside the list does not change when the box appears: the box is a background that grows around it, and the 6 px above come from the box's margins, which the previous row's spacing absorbs (animate a `spread` 0→1 value and derive the margins from it; the header's `y` relative to the list content must stay the same as closed plus `6 * spread` for rows above it only — see the test). Only one section is open at a time.
- Search button: at the bottom, a clip wrapper whose height goes 0 → 34 + 6 (6 px gap above) while `row.dirty`; inside it a full-width 34 px button, radius 10, fill `row.pendingFill`, white "Search" text, `objectName: "listSearch"`; click calls `row.submit()` and closes the list.
- Row visibility is `row.filterKeys.indexOf(key) >= 0`. When `booru` leaves `filterKeys` while its section is open, `openSection` resets to "".
- Keyboard (focus is in the list while it is open): Up and Down move the current row among visible rows (and onto the Search button when shown); Left and Right move among the current row's choices (dots, media icons, orders) and to the pin as the last stop; Space or Enter toggles the current choice, opens or closes a section, flips Blacklist, or toggles the pin; Tab from an open section's header goes into the section; Escape closes an open section first, then the list, and returns focus to the query (`opener: row.inputItem`).
- Closing keeps staged changes. `SearchRow.menuOpen` includes the list and the four item popovers; `closeFilterPopovers()` closes the item popovers but, like the booru menu, not the list while a section's own action (booru pick with Multi, order pick) is the cause.
- `filterButton` on desktop: `filterList.toggle(filterButton)`.

- [ ] **Step 1: Write the failing tests** in `tests/tst_searchbar.cpp` (set `Motion.forceReduced = true` in the test QML so geometry is final at once):

```cpp
void listRowsFollowThePage()          // default row: filterRow_rating, _media, _posted, _order visible;
                                      // _booru and _blacklist not; CollectionView-like row
                                      // (showDates:false, sorts with "Date added" first): five orderChoice items
void listEvenPadding()                // first row's icon: 16 px from the panel's left and top edge;
                                      // last row's icon: 16 px from the bottom edge (not dirty);
                                      // a pin's icon: 16 px from the panel's right edge; the pin
                                      // button is 3 px inside its row on top, right and bottom
void pinInTheListAddsABarItem()       // click filterRow_media's filterPin -> barItem_media visible,
                                      // Prefs.searchPins contains "media"; click again -> gone
void hoverNameReplacesTheRowName()    // move the mouse onto the third ratingDot in the list ->
                                      // filterRow_rating's filterRowName text == "Questionable";
                                      // move away -> "Rating"; the name item's x and the row's width
                                      // are unchanged
void choicesHaveNoDeadStrip()         // step the mouse in 1 px steps from the first ratingDot's centre to
                                      // the last one's: the row name is never "Rating"; the switch from
                                      // one name to the next happens at the midpoint between the two
                                      // dots (±1 px). Same for mediaToggle and orderChoice.
void sectionOpensWithoutMovingItsRow()// y of filterRow_posted's filterRowHeader in the list content
                                      // before and after a click on the row: equal. The click lands at
                                      // x = 2 inside the row (far left) and still opens it.
void oneSectionAtATime()              // two boorus; open Posted, then Booru -> openSection "booru",
                                      // Posted's filterSection height 0
void orderInTheListSearchesAtOnce()   // click the "Oldest" orderChoice -> one search emission with
                                      // sort "Oldest"; the list is still opened
void blacklistRowFlipsOnAnyClick()    // blacklistState "on": click on the row's name -> one
                                      // blacklistToggleRequested
void searchButtonAppearsWhenDirty()   // listSearch wrapper height 0; click a ratingDot -> height 40;
                                      // click listSearch -> one search emission, list closed
void booruSectionClosesWhenTheChoiceGoes() // open Booru; set boorus to one entry (booru still the
                                      // default) -> openSection "", filterRow_booru not visible
void keyboardWalksTheList()           // open with the filter button focused + Space; Down, Down ->
                                      // media row current; Right, Space -> draftMedia lost "Images";
                                      // Escape -> list closed, row.fieldFocused true
```

- [ ] **Step 2: Run** `ctest --preset dev -R '^searchbar$'` — expected: FAIL (no `filterList`).
- [ ] **Step 3: Implement** `FilterListRow`, `FilterList`, and wire `SearchRow`.
- [ ] **Step 4: Run** `ctest --preset dev` — expected: all PASS.
- [ ] **Step 5: Commit** — `Search row: filter list with the controls in its rows`

---

### Task 7: Entry points and pages

**Files:**
- Modify: `src/app/qml/explore/SearchRow.qml` (`openBooruMenu`, `submit`, failed-booru click), `src/app/qml/pages/ExplorePage.qml` (around lines 686 to 700 and 719 to 760), `src/app/qml/collections/CollectionView.qml` (around lines 561 to 580), `src/app/qml/Main.qml` (View menu, lines 84 to 110)
- Test: `tests/tst_searchbar.cpp`, `tests/tst_boorumenu.cpp`

**Interfaces:**
- Consumes: `FilterList.openWith(anchor, section)`, `openItem(key)`, `showGeneral()`, `barKeys`.
- Produces: `SearchRow.openFilterSection(key)`: when `key` is in `barKeys`, opens that item's popover or menu; else `filterList.openWith(filterButton, key)` (compact: opens `filtersSheet`). `openBooruMenu()` becomes `openFilterSection("booru")` and stays callable by the pages. `Shell.resizeThumbnails(int steps)`: `Prefs.rowHeight = clamp(Prefs.rowHeight + 15 * steps, 110, 300)`.

- [ ] **Step 1: Write the failing tests**

```cpp
// tst_searchbar.cpp
void invertedDatesOpenPosted()        // draftFrom "2026-02-01", draftTo "2026-01-01", posted not pinned:
                                      // submit() -> no search emission, filterList opened with
                                      // openSection "posted". With "posted" pinned: postedItemPop opened.
void chooseABooruOpensTheSection()    // two boorus, booru not pinned: openBooruMenu() -> filterList
                                      // opened, openSection "booru". Pinned: booruMenu opened.
void failedBooruOpensTheSection()     // multi with one failed state: click failedBooru -> same as above
void thumbnailStepsStayInRange()      // Prefs.rowHeight 190; Shell.resizeThumbnails(1) -> 205;
                                      // 295 + 1 -> 300; 110 - 1 -> 110
```

In `tests/tst_boorumenu.cpp`, the helper `open(row)` keeps working through `openBooruMenu()` only when Booru is pinned; pin it in `row()` (set the pref before creating the window) so the menu tests keep testing `BooruMenu`.

- [ ] **Step 2: Run** `ctest --preset dev -R 'searchbar|boorumenu'` — expected: FAIL on the new tests.
- [ ] **Step 3: Implement.** In `submit()` replace `datePop.openFor(dateButton)` with `openFilterSection("posted")`.
- [ ] **Step 4: "Show General".** `Gallery`'s empty state shows `emptyText` only. In `ExplorePage.qml` and `CollectionView.qml`, where `safeFilterEmpty` is true, show a `PbButton { text: qsTr("Show General"); objectName: "showGeneral" }` under the empty text (follow how `ExplorePage` places the "Choose a booru" button of the booru-problem empty state, lines 719 to 760) that calls the page's search row `showGeneral()`.
- [ ] **Step 5: View menu.** In `Main.qml` after the sidebar entry add a separator and two items: "Larger thumbnails" (`window.accel("Ctrl++")`, also reachable as `Ctrl+=`) and "Smaller thumbnails" (`window.accel("Ctrl+-")`), `enabled: window.menuReady`, calling `Shell.resizeThumbnails(1)` and `(-1)`. Check `rg -n '"Ctrl\+\+"|"Ctrl\+-"|"Ctrl\+="' src` finds no earlier use (the viewer's zoom keys are single keys handled in `Viewer.qml`; if the viewer is open, the menu items must not fire: add `&& !Shell.viewerCovers` to `enabled`).
- [ ] **Step 6: Run** `ctest --preset dev` — expected: all PASS.
- [ ] **Step 7: Commit** — `Search row: entry points open the filter list; Show General; thumbnail size in the View menu`

---

### Task 8: Animated order icon

**Files:**
- Create: `src/app/orderglyph.h`, `src/app/orderglyph.cpp`, `tests/tst_orderglyph.cpp`
- Modify: `src/app/qml/explore/OrderIcon.qml`

**Interfaces:**
- Produces, in namespace `panbooru::app::orderglyph`:
  - `enum Glyph { Newest, Oldest, TopScore, Random, DateAdded }`; `Glyph glyphFor(const QString &iconName)` (`sort`, `up`, `star`, `shuffle`, `clock-plus`).
  - `struct Stroke { QPainterPath path; qreal opacity = 1; };`
  - `QList<Stroke> rest(Glyph g)` — the icon's strokes in a 24 by 24 box.
  - `QList<Stroke> frame(Glyph from, Glyph to, qreal u)` — `u` in 0..1, linear time.
  - `int durationMs(Glyph from, Glyph to)` — 560 for Newest↔Oldest, else 640.
- Produces `OrderGlyph` (`QQuickPaintedItem`, `QML_ELEMENT`): properties `QString from`, `QString to`, `qreal progress`, `QColor color`; paints `frame(...)` scaled from 24 to the item's size with a round-capped, round-joined pen of width 2 (in 24-unit space), antialiased.

**Port from the mockup** (`DRAW`, `starPath`, `drift`, `flip`, `drawn`, `morphFrame`, `warp` in the mockup's script; the numbers below are the mockup's):
- `warp(u) = 1 − (1 − u)^5`.
- Newest↔Oldest (`flip`): `v = warp(u)` towards Oldest, `1 − warp(u)` towards Newest; `s = cos(π·v)`; the arrow (shaft `M7 4V20`, head `m3 16 4 4 4-4`) is drawn with the transform translate(0, 12 − 12·s) scale(1, s); the three lines (lengths 4, 7, 10 from x = 11) sit at `y = 4 + 4k + 8·clamp((v − 0.06k) / 0.88)` for k = 0, 1, 2.
- Every other pair: `w = warp(u)`; the old glyph is drawn at `p = 1 − clamp(w / 0.45)`, the new at `p = clamp((w − 0.2) / 0.8)`.
- Drawn at `p`, stroke by stroke with the windows from `DRAW` (start, end): a stroke shows the fraction `clamp((p − a) / (b − a))` of its length from its start (use `QPainterPath::percentAtLength` / a trimmed copy). Newest and Oldest use the six strokes and windows of `DRAW[0]` and `DRAW[1]`; Random uses `drift`; Top score uses `starPath(p)`; Date added: the clock's circle arc window (0, 0.6), its hands (0.3, 0.7), the plus strokes (0.6, 1) and (0.7, 1).
- Top score (`starPath`): `k = 0.3 + 0.7p`; rotation `−54°·(1 − p)`; centre (12, 12.68); ten vertices alternating outer radius `(5.4 + 5.28p)·k` and inner `5.4·k`; corner rounding `0.55k` (outer) and `1.7k` (inner) with quadratic curves; closed. At `p = 1` use the icon's own star path.
- Random (`drift`): two groups of strokes (`[0,1,2]` and `[3,4,5,6]` of `DRAW[3]`); group n uses `q = clamp((p − 0.22n) / 0.78)`, is translated by `−11·(1 − q)` in x and has opacity `clamp(1.6q)`; not drawn at `q = 0`.

`OrderIcon.qml`: shows `Icon { name: iconName }` at rest. When `iconName` changes while the item is visible and `Motion.ms(1) > 0`: hide the `Icon`, show an `OrderGlyph` of the same size and color with `from` the previous name and `to` the new one, run `NumberAnimation` on `progress` 0→1 with `Easing.Linear` over `Motion.ms(orderglyph duration)` (expose the duration as `OrderGlyph.duration`, read-only), then show the `Icon` again. A change during a running animation restarts from the icon that was the target. `OrderChoices` in the list keeps plain icons.

- [ ] **Step 1: Write the failing tests** in `tests/tst_orderglyph.cpp`

```cpp
static QRectF bounds(const QList<Stroke> &s);   // united boundingRect of strokes with opacity > 0

void endsAtTheTargetIcon_data();  // every ordered pair of the five glyphs
void endsAtTheTargetIcon();       // bounds(frame(a, b, 1.0)) == bounds(rest(b)) within 0.01;
                                  // stroke count equals rest(b)'s; every opacity == 1
void startsAtTheSourceIcon();     // same for frame(a, b, 0.0) against rest(a)
void staysInsideTheBox();         // for u in 0, 0.02 .. 1 and every pair: bounds within
                                  // QRectF(-11, 0, 35, 24) united with (0,0,24,24), i.e. only Random's
                                  // drift may start left of the box, nothing above, below or right
void oldIconIsGoneEarly();        // pair Newest->Random at u = 0.25 (warp 0.76 > 0.45): no stroke of
                                  // the frame lies within rest(Newest)'s shaft x == 7 column
void flipPassesThroughFlat();     // Newest->Oldest: at the u where warp(u) == 0.5 the arrow's bounding
                                  // height is < 0.5; the three lines' y are 4,8,12 at u=0 and 12,16,20 at u=1
void starNeverCollapses();        // TopScore arriving: every frame with p > 0 has a closed path with
                                  // area > 3 (a bud, not a line)
void durations();                 // (Newest, Oldest) 560; (Oldest, Random) 640
```

- [ ] **Step 2: Run** `cmake --preset dev && cmake --build --preset dev --target tst_orderglyph` — expected: does not compile.
- [ ] **Step 3: Implement** `orderglyph.{h,cpp}` and `OrderGlyph`; then `OrderIcon.qml`.
- [ ] **Step 4: Add to `tests/tst_searchbar.cpp`:** `orderIconRestsAsAPlainIcon()` — with `Motion.forceReduced = true`, after `draftSort = "Random"` the bar item contains a visible `Icon` named `shuffle` and no visible `OrderGlyph`; with motion on, after `QTRY_VERIFY` (timeout 2000) the same holds.
- [ ] **Step 5: Run** `ctest --preset dev -R 'orderglyph|searchbar'` — expected: PASS.
- [ ] **Step 6: Commit** — `Search row: the order icon animates between orders`

---

### Task 9: Motion

**Files:**
- Modify: `src/app/qml/components/Popover.qml`, `src/app/qml/explore/FilterList.qml`, `FilterListRow.qml`, `SearchRow.qml`, `BarItem.qml`
- Test: `tests/tst_searchbar.cpp`

**Interfaces:**
- Produces on `Popover`: `property bool lively: false`. When true: `enter` = opacity 0→1, scale 0.95→1 and a 6 px rise (`y` from +6 to its place; use a `Translate` on the background and content so the popup's own `x`/`y` bindings stay), `Motion.ms(220)`, `Easing.OutQuint`, `transformOrigin` at the corner nearest the anchor; `exit` = opacity →0 and scale →0.98, `Motion.ms(110)`. `lively` is set on `FilterList` and the four item popovers; `BooruMenu` opened from a bar item also sets it (replace its empty `enter`/`exit` only in that case).

**Animations to add** (all `Motion.ms`, `Easing.OutQuint`):
- `FilterListRow` section: one `spread` value 0↔1 over 260 ms drives the section's height (clip), the 6 px margins, the box's opacity and the chevron's rotation together. Closing one section and opening another run at the same time.
- `FilterList` Search button wrapper: height over 260 ms.
- Bar items: an item entering or leaving `barKeys` animates its `Layout.preferredWidth` between 0 and its implicit width and its opacity between 0 and 1 over 260 ms, clipped; it stays instantiated (the `Repeater` is over `filterKeys`), `visible` is `width > 0`, and it is not focusable or clickable while leaving. The layout's 2 px spacing around a hidden item must not remain or pop: put each item in a wrapper whose width is `shown * (implicitWidth + 2)` and set the row spacing for those wrappers to 0. A width-driven change (`barRoomy` flipping) is instant: animate only when `Prefs.searchPins` or `filterKeys` changed.
- Rating dots and media icons already fade (Task 5).

- [ ] **Step 1: Write the failing tests**

```cpp
void barItemLeavesWithoutAJump()     // motion on; unpin "order"; sample filterButton's x every frame
                                     // (QQuickWindow::afterAnimating or a 4 ms timer) until
                                     // barItem_order is not visible: the sequence is monotonic and the
                                     // last animated value differs from the resting x by < 1 px
void barItemEntersFromZero()         // pin "media": first sampled width < its implicit width,
                                     // final width == implicit width, opacity 1
void narrowingIsInstant()            // shrinking the row so barRoomy flips: barKeys == [] and the
                                     // items' wrappers have width 0 in the same event loop turn
void sectionAnimatesAsOne()          // open Posted: while spread is between 0 and 1 the header's y in
                                     // the list content never changes
void reducedMotionIsInstant()        // Motion.forceReduced: after one processEvents() a toggled pin
                                     // and an opened section are at their final geometry
```

- [ ] **Step 2: Run** `ctest --preset dev -R '^searchbar$'` — expected: FAIL (`barItemEntersFromZero`, `sectionAnimatesAsOne` see no intermediate values).
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `ctest --preset dev` — expected: all PASS. Run it three times; a test that fails once is a timing bug to fix, not to retry.
- [ ] **Step 5: Commit** — `Search row: motion for the list, its sections and the bar items`

---

### Task 10: Docs, full check, hand-over

**Files:**
- Modify: `docs/NATIVE-PLAN.md`, `AGENTS.md` only if a command or layout line became wrong (it should not)

- [ ] **Step 1: Record the change** in `docs/NATIVE-PLAN.md` where the search row and the navigation pill are described (`rg -n "navigation pill|NavPill|search row|Gallery options|Blacklist on" docs/NATIVE-PLAN.md`): the one navigation pill, the search pill, pins (`panbooru-search-pins`), the filter list, Rating hidden in a safe workspace with "Show General", thumbnail size in Settings and the View menu, and the motion exception. Do not edit `docs/spec/`.
- [ ] **Step 2: Sweep for leftovers.** `rg -n "booruChip|booruButton|ratingButton|blacklistPill|optionsButton|SidebarToggle|dateButton|sortButton|mediaButton" src tests docs/NATIVE-PLAN.md` — expected: no hits in `src` or `tests` (docs may mention them as history only).
- [ ] **Step 3: Full build and tests.** `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` — expected: 0 failures. Then `cmake --preset asan && cmake --build --preset asan && ctest --preset asan -R 'searchbar|orderglyph|boorumenu|evenpadding|prefs'` — expected: 0 failures, no sanitizer report.
- [ ] **Step 4: Reload the app.** `tools/dev/reload` — expected: exit 0, no QML errors in `build/dev/dev-reload/app.log`.
- [ ] **Step 5: Commit** — `Docs: search bar and filter list in the native plan`
- [ ] **Step 6: Tell the owner what to look at** (the spec's "Checks the owner does"): the order icon's duration, the bar item animation, the list's spacing, the selection bar inside the pill, the compact layout, a narrow window with a wide sidebar, and Favorites with its fifth order.
