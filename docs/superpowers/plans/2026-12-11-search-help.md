# Search Help Panel Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A help button in the search row opens a panel of search-syntax examples that fit the place it was opened; clicking one adds it to the query.

**Architecture:** The examples are data in `src/core/searchhelp` (QtCore only), so a Qt test can check each one against the real tokenizer. The existing `QuerySyntax` QML singleton exposes them. A new `SearchHelp.qml` popover in the search row renders them; `SearchRow.qml` owns the button, the F1 key and the insertion.

**Tech Stack:** Qt 6, C++20, QML, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-11-search-help-design.md`

## Global Constraints

- No middle dot ("·") in any UI text or doc.
- `src/core/` includes QtCore only.
- The panel never shows syntax that does not work where it was opened.
- The panel opens only when asked (button, F1, phone filters-sheet row).
- Dev preset builds with `-Wall -Wextra -Wpedantic -Werror`; format C++ with `.clang-format`.
- Do not verify with screenshots or clicking in the desktop app. Verify with tests and `tools/dev/reload`.
- Commit only the files the task touched. End commit messages with
  `Co-Authored-By: Claude Fable 5.2 <noreply@anthropic.com>`.

## Review Focus

1. Draft already ends in a space, or is empty: the inserted example must not produce a leading or double space. (Task 1 test `appendHandlesSpacing`.)
2. Draft ends inside an unfinished OR group (`{cat ~ `): the example goes after the text as typed, nothing is rewritten or dropped. (Task 1 test `appendKeepsUnfinishedGroup`.)
3. Clicking `rating:g` or `date:2024-05`: it must be staged into the filter exactly as when typed, including in a safe workspace where ratings are locked. (Task 2 step 4 routes insertion through the typed-edit path; hand check listed in Task 2.)
4. An example that the place cannot apply slipping into the list after a later edit to the data. (Task 1 tests `localEntriesAreValidLocally`, `exploreOnlyEntriesAreInvalidLocally`.)
5. Window narrower than the panel: it must open as a bottom sheet, not clipped. (`Popover` does this when the content is wider than the window minus 32; hand check in Task 2.)

---

### Task 1: Help data and insertion in core

**Files:**
- Create: `src/core/searchhelp.h`, `src/core/searchhelp.cpp` (picked up by the core glob)
- Test: `tests/tst_searchhelp.cpp` (picked up by the tests glob)

**Interfaces:**
- Consumes: `panbooru::core::tokenizeQuery(const QString &, bool local)`, `QueryEdit` from `core/querytokens.h`.
- Produces, in namespace `panbooru::core`:

```cpp
enum class SearchHelpWhere { Both, Explore, Local };
struct SearchHelpEntry {
    QString group;    // "Tags" or "Filters"
    QString example;  // text put into the field
    QString meaning;
    SearchHelpWhere where;
};
/// Every entry, in display order.
QList<SearchHelpEntry> searchHelpEntries();
/// The entries for one place: Both plus Local (local = true) or Both plus Explore.
QList<SearchHelpEntry> searchHelpEntries(bool local);
/// The closing note for one place.
QString searchHelpNote(bool local);
/// `text` with `example` and one trailing space appended; exactly one space separates it from
/// existing text (trailing whitespace of `text` collapses to one space). Cursor at the end.
QueryEdit appendQueryExample(const QString &text, const QString &example);
```

- [ ] **Step 1: Write the failing tests** in `tests/tst_searchhelp.cpp` (class `TstSearchHelp`, `QTEST_APPLESS_MAIN`). A helper `invalidLocally(example)` returns true when any span of `tokenizeQuery(example, true)` has `invalid`; `invalidAnywhere(example)` does the same with `local = false`.

```cpp
void entriesAreComplete()            // every entry: group, example, meaning non-empty;
                                     // group is "Tags" or "Filters"; no field contains QChar(0x00B7)
void placesFilter()                  // searchHelpEntries(true) has no Explore entry and
                                     // searchHelpEntries(false) has no Local entry; both non-empty;
                                     // sizes sum to all + count(Both)
void noEntryBreaksSyntax()           // !invalidAnywhere(e.example) for every entry
void localEntriesAreValidLocally()   // !invalidLocally(e.example) for every entry of searchHelpEntries(true)
void exploreOnlyEntriesAreInvalidLocally() // invalidLocally(e.example) for every Explore entry
void notesDiffer()                   // both notes non-empty, different, no QChar(0x00B7)
void appendHandlesSpacing()
    // appendQueryExample("", "-hat")        -> text "-hat ",      cursor 5
    // appendQueryExample("cat", "-hat")     -> text "cat -hat ",  cursor 9
    // appendQueryExample("cat  ", "-hat")   -> text "cat -hat ",  cursor 9
void appendKeepsUnfinishedGroup()
    // appendQueryExample("{cat ~ ", "*_hair") -> text "{cat ~ *_hair ", cursor 14
```

- [ ] **Step 2: Run to verify it fails**

Run: `cmake --preset dev && cmake --build --preset dev`
Expected: build fails, `core/searchhelp.h` not found.

- [ ] **Step 3: Implement `searchhelp.h` / `searchhelp.cpp`** with exactly these entries, in this order (plain English strings, no `tr`; core has no translations today):

| group | example | meaning | where |
|---|---|---|---|
| Tags | `blue_hair smile` | Posts with both tags | Both |
| Tags | `-hat` | Posts without this tag | Both |
| Tags | `{cat ~ dog}` | Posts with either tag | Both |
| Tags | `{cat ~ -dog}` | Posts with cat, or without dog | Both |
| Tags | `*_hair` | Any tag ending in _hair | Both |
| Filters | `rating:g` | General only; also s, q and e | Both |
| Filters | `score:>=50` | Score of 50 or more | Both |
| Filters | `width:>=1920` | At least 1920 pixels wide; height: works the same | Both |
| Filters | `id:>1000` | Post id above 1000 | Both |
| Filters | `md5:abc*` | File hash starting with abc | Local |
| Filters | `date:2024-05` | Posted in May 2024 | Explore |
| Filters | `date:2024-05..2024-07` | Posted from May to July 2024 | Explore |
| Filters | `sort:random` | Random order | Explore |

Notes: Explore: `Filters cannot go inside { } groups.` Local: `date:, sort:, user: and similar are not available here.`

Before keeping the `width:` row as Both, confirm `isQueryMetaKey(u"width")` is true and that nothing in `src/backend/source/` strips or rejects `width:`/`height:` before the Gelbooru request. If either fails, make that row Local and say so in the commit message.

- [ ] **Step 4: Run tests**

Run: `cmake --build --preset dev && ctest --preset dev -R '^searchhelp$' --output-on-failure`
Expected: 1 test passed. If `exploreOnlyEntriesAreInvalidLocally` or `localEntriesAreValidLocally` fails, the data is wrong, not the test: fix the row's `where` or drop the row.

- [ ] **Step 5: Commit**

```bash
git add src/core/searchhelp.h src/core/searchhelp.cpp tests/tst_searchhelp.cpp
git commit -m "Search help: examples per place, checked against the tokenizer"
```

### Task 2: Button, panel and insertion in the search row

**Files:**
- Modify: `src/app/querysyntax.h`, `src/app/querysyntax.cpp`
- Create: `src/app/qml/explore/SearchHelp.qml`, `src/app/icons/help.svg`
- Modify: `src/app/qml/explore/SearchRow.qml` (properties near line 66, `openFilter` near 263, key handler near 506, embedded filter buttons near 644, popovers near the other `Popover`s)
- Modify: `src/app/qml/explore/FiltersSheet.qml` (after the "Gallery options" row)
- Modify: `docs/features/search-field.md`
- Test: `tests/tst_searchhelp.cpp`

**Interfaces:**
- Consumes: Task 1's `searchHelpEntries(bool)`, `searchHelpNote(bool)`, `appendQueryExample`.
- Produces on `QuerySyntax`:

```cpp
/// [{group, example, meaning}] for one place, in display order.
Q_INVOKABLE QVariantList helpEntries(bool local) const;
Q_INVOKABLE QString helpNote(bool local) const;
/// {text, cursor}: core appendQueryExample.
Q_INVOKABLE QVariantMap appendExample(const QString &text, const QString &example) const;
```

- Produces in `SearchRow.qml`: `function insertExample(example)`, `openFilter("help", anchor)`.
- Produces `SearchHelp.qml`: a `Popover` with `property bool local` and `signal picked(string example)`.

- [ ] **Step 1: Write the failing test** in `tests/tst_searchhelp.cpp` (switch to `QTEST_MAIN` if `QuerySyntax` needs an application object):

```cpp
void bridgeMatchesCore()
    // QuerySyntax q;
    // q.helpEntries(true).size() == searchHelpEntries(true).size(); same for false
    // first map of helpEntries(false) has keys group, example, meaning with the core values
    // q.helpNote(true) == searchHelpNote(true)
    // q.appendExample("cat", "-hat") == {text: "cat -hat ", cursor: 9}
```

- [ ] **Step 2: Run to verify it fails**

Run: `cmake --build --preset dev`
Expected: build fails, `helpEntries` is not a member of `QuerySyntax`.

- [ ] **Step 3: Implement the three `QuerySyntax` methods**, add them to the class comment, then run `ctest --preset dev -R '^searchhelp$' --output-on-failure`. Expected: passes.

- [ ] **Step 4: Add the icon.** `src/app/icons/help.svg`: copy the `<svg ...>` opening tag from `calendar.svg` unchanged and use Lucide's circle-help body (same ISC licence as the others, covered by `icons/LICENSE`):

```xml
<circle cx="12" cy="12" r="10"/><path d="M9.09 9a3 3 0 0 1 5.83 1c0 2-3 3-3 3"/><path d="M12 17h.01"/>
```

- [ ] **Step 5: Write `SearchHelp.qml`.** A `Popover` (so it turns into a bottom sheet by itself when too wide). Content, top to bottom: title "Search help" (`qsTr`); for each group in `QuerySyntax.helpEntries(local)` a muted group heading, then one row per entry: the example on the left in the font and size of the search field input, the meaning on the right in `Theme.textMuted`, wrapping; last, `QuerySyntax.helpNote(local)` in muted 12 px text. Content width 420. Each row is a focusable item: hover `Theme.popupHover`, `FocusRing`, Tab reaches it, Enter, Space or click emits `picked(example)` and closes the popover. `Accessible.role: Accessible.Button`, `Accessible.name` is example plus meaning. Follow an existing popover in `SearchRow.qml` (the sort popover) for paddings, radii and fonts. Add a header comment in the style of the neighbouring files.

- [ ] **Step 6: Wire it into `SearchRow.qml`.**
  - `SearchHelp { id: helpPop; local: root.localSyntax; onPicked: example => root.insertExample(example) }`.
  - An `IconButton { id: helpButton }` after `mediaButton`: `visible: !Shell.compact`, `iconName: "help"`, `label: qsTr("Search help")`, `shortcut: "F1"`, `iconSize: 17`, 30 x 30, `active: helpPop.visible`, `focusPolicy: Qt.TabFocus`, `onPressed: root.dismissed = true`, `onClicked: helpPop.toggle(helpButton)`.
  - `menuOpen` also includes `helpPop.visible`.
  - `openFilter` gets `case "help": helpPop.toggle(anchor); break;`.
  - In the input's `Keys.onPressed`: `Qt.Key_F1` toggles `helpPop` on `helpButton` (on `filtersButton` when `Shell.compact`) and accepts the event.
  - `function insertExample(example)`: take `QuerySyntax.appendExample(input.text, example)`, write it with `writeText`, set the cursor, then run the same handler a typed edit runs (`onDraftEdited`), so `rating:` and `date:` examples are staged into their filters exactly as when typed; set `dismissed = true`, `suggestIndex = -1`, restart `categoryTimer`, `input.forceActiveFocus()`. It does not call `submit()`. Read `insertSuggestion` and `onDraftEdited` first and keep to their order of operations.
  - Add two lines to the file's header comment describing the help button and `insertExample`.

- [ ] **Step 7: Phone layout.** In `FiltersSheet.qml`, after the "Gallery options" `FilterRow`: `FilterRow { icon: "help"; label: qsTr("Search help"); onActivated: root.row.openFilter("help", this) }`.

- [ ] **Step 8: Document it.** Add a short "Search help" section to `docs/features/search-field.md`: where the button is, that the list depends on the place, that a click adds the example and stages `rating:` and `date:`, F1, and that the examples live in `src/core/searchhelp.cpp` and are checked by `tst_searchhelp`.

- [ ] **Step 9: Build, test, reload**

Run: `cmake --build --preset dev && ctest --preset dev --output-on-failure`
Expected: all tests pass (includes `evenpadding`, which may check new QML paddings; fix what it reports).

Run: `tools/dev/reload`
Expected: exits 0 with no QML load errors (a QML file was added, so it restarts the app).

- [ ] **Step 10: Commit**

```bash
git add src/app/querysyntax.h src/app/querysyntax.cpp src/app/qml/explore/SearchHelp.qml \
        src/app/qml/explore/SearchRow.qml src/app/qml/explore/FiltersSheet.qml \
        src/app/icons/help.svg docs/features/search-field.md tests/tst_searchhelp.cpp
git commit -m "Search help: button and panel in the search row"
```

- [ ] **Step 11: Report what only the running app can show**, for the user to check by hand:
  - Explore: the button sits after the media filter; the panel lists `date:` and `sort:` and no `md5:`.
  - An album or Favorites: the panel lists `md5:` and no `date:` or `sort:`.
  - Clicking `-hat` adds it to the query without searching; clicking `rating:g` and `date:2024-05` sets the rating and date filters; in a safe workspace `rating:g` leaves the lock intact.
  - F1 in the search field opens and closes the panel; Escape closes it and focus returns.
  - A narrow window: the Filters sheet has a "Search help" row and the panel opens as a bottom sheet.
