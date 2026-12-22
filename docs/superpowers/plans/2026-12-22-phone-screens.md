# Phone Screens Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Finish the compact layout, so the viewer, albums, favorites, saved searches and settings work on a phone screen.

**Architecture:** The existing QML files adapt when `Shell.compact` is true (window narrower than 700). No forked phone screens. Touch swipes in the viewer feed the existing `SwipeTracker` and slide, so a finger and a trackpad share one motion.

**Tech Stack:** Qt 6.12, QML, C++20, Qt Test on the offscreen platform.

**Spec:** `docs/superpowers/specs/2026-12-22-phone-screens-design.md`

This replaces Tasks 7 to 10 of `docs/superpowers/plans/2026-12-08-phone-layout.md`.

## Global Constraints

- Reference sizes: 411 x 918 (Pixel 11 Pro, estimated) and 360 wide. Nothing scrolls sideways at either.
- Anything tappable in compact is at least 48 high and wide (`Theme.touchTarget`), except text links and tag rows, which are 48 high only.
- At 700 and wider nothing moves or behaves differently. `Theme.touchTarget` is 0 there; use `Math.max(old, Theme.touchTarget)`.
- Layout depends on `Shell.compact`, never on `Qt.platform.os`.
- No new animations, other than content following the finger.
- No "·" in UI text. Sentence case, `qsTr`, only `Theme` tokens for new colors.
- No Android build work.
- Other sessions have uncommitted edits in the shared checkout (`AppShell.qml`, `Shell.qml`, `SearchRow.qml`, `NavPill.qml`, `MenuButton.qml` and more). Work in a git worktree on branch `phone-screens` off `native`. Never stage, edit or revert their files.
- No computer use. Verify with tests and with PNGs the tests write.

## Review Focus

1. **A second finger lands during a swipe:** the swipe is dropped, the pinch takes over, and the post does not change. (Task 2)
2. **Widening past 700 with a details sheet or a settings section open:** the desktop panel, or the desktop Settings at that section, shows and no sheet or stale Back layer stays behind. (Tasks 3 and 7)
3. **A long-press then lifting the finger:** opens the menu only; it does not also open the album or search. (Task 5)
4. **Swiping on the first or last post, or on a blurred or video post:** the ends give way and spring back; blurred and video posts swipe like images. (Task 2)
5. **Long translated or user text at 360 wide** (workspace name in Settings, 80-character album name): it wraps or elides and pushes no control off screen. (Tasks 6 and 7)

---

### Task 1: Test scene and touch-size controls

**Files:**
- Create: `tests/phonescene.h`, `tests/tst_phonelayout.cpp`
- Modify: `tests/CMakeLists.txt` (link `tst_phonelayout` with `panbooru_appplugin Qt6::Quick`)
- Modify: `src/app/qml/components/{PbButton,PbTextField,PbComboBox,PbSwitch,PbCheckBox,PbSlider}.qml`, `src/app/qml/sidebar/TaskButton.qml`

**Interfaces:**
- Produces, in `phonescene.h`:
  - `class PhoneScene { PhoneScene(const QByteArray &body, QSize size = {411, 918}); QQuickWindow *window(); QQuickItem *item(const char *objectName); TestBackend &backend(); void tap(QPointF); void hold(QPointF); void swipe(QPointF from, QPointF to, int ms); void shot(const QString &name); }`. It builds a `Window` around `body` with an `AppContext` (as `tst_albumpage.cpp` does) and sets `Shell.window` to it. Touch goes through `QTest::createTouchDevice()`.
  - `shot` writes `window()->grabWindow()` to `$PANBOORU_SHOT_DIR/<name>-<width>.png`, and does nothing when that variable is unset.
  - `QStringList outside(QQuickItem *root)`: visible `QQuickControl` and `QQuickText` items whose scene rect goes past the left or right window edge.
  - `QStringList smallTargets(QQuickItem *root)`: visible, enabled `QQuickAbstractButton`, `QQuickComboBox` and `QQuickTextField` items less than 48 high. Both return type, objectName and rect for the failure message.

- [ ] **Step 1: Write the failing tests:** `controlsAreTouchSize()` puts one of each control in a column and asserts `QCOMPARE(smallTargets(root), QStringList())` at 411. `controlsKeepDesktopSize()` does the same at 1280 and asserts the heights: PbButton `Theme.controlHeight`, PbTextField 36, PbComboBox `Theme.controlHeight`, PbSwitch 28, PbCheckBox 28, PbSlider 24, TaskButton 24.
- [ ] **Step 2: Run** `cmake --build --preset dev && ctest --preset dev -R phonelayout`. Expected: `controlsAreTouchSize` FAILS, `controlsKeepDesktopSize` passes.
- [ ] **Step 3: Implement** `implicitHeight: Math.max(<current>, Theme.touchTarget)` in each control. The drawn switch track, check box and slider groove keep their size and stay vertically centred. `PbButton.leftPadding` with an icon stays at its value for `Theme.controlHeight`.
- [ ] **Step 4: Run** `ctest --preset dev`. Expected: all pass, `evenpadding`, `searchbar` and `boorumenu` included.
- [ ] **Step 5: Commit** "Phone layout: touch-size controls and a phone test scene".

### Task 2: Viewer gestures

**Files:**
- Modify: `src/app/viewerlogic.h`, `src/app/viewerlogic.cpp`, `src/app/qml/Viewer.qml`, `src/app/qml/viewer/ViewerStage.qml`, `src/app/qml/viewer/VideoSurface.qml`, `src/app/qml/viewer/NotesLayer.qml`, `src/app/qml/AppShell.qml` (the drawer's `interactive` line only)
- Test: `tests/tst_viewernav.cpp`, `tests/tst_phoneviewer.cpp` (create; link like Task 1; reuse the five-post scene from `tst_viewerflight.cpp`)

**Interfaces:**
- Consumes: `PhoneScene` (Task 1).
- Produces: `Q_INVOKABLE bool ViewerLogic::swipeCloses(double dx, double dy) const`; `ViewerStage` signals `tapped()` and `touchDrag(int phase, real dx, real dy)` (`phase` is a `Qt::ScrollPhase`, deltas since the last call); `Viewer.toggleControls()`.

- [ ] **Step 1: Write the failing tests.** In `tst_viewernav.cpp`:

```cpp
void swipeCloses()
{
    ViewerLogic logic;
    QVERIFY(logic.swipeCloses(5, 150));
    QVERIFY(!logic.swipeCloses(5, 119));    // too short
    QVERIFY(!logic.swipeCloses(110, 150));  // diagonal: needs dy > 1.5 * |dx|
    QVERIFY(!logic.swipeCloses(0, -200));   // up
}
```

In `tst_phoneviewer.cpp`, opened on post 2 of 0 to 4:

| Test | Action | Assertion |
|---|---|---|
| `swipeLeftIsNext` | swipe 300 to 80 | `index` becomes 3 |
| `swipeRightIsPrevious` | swipe 80 to 300 | `index` becomes 1 |
| `postFollowsTheFinger` | press, move 100 left, no release | `slideX` within 12 of -100 |
| `shortSwipeSpringsBack` | 40 px in 400 ms | `index` 2, `slideX` settles at 0 |
| `lastPostGivesWay` | on post 4, drag left 200 | `abs(slideX) < 100`; `index` stays 4 |
| `blurredAndVideoSwipe` | swipe left on a blacklisted, then a video post | `index` moves on |
| `swipeDownCloses` | 200 px down | `closing` true |
| `zoomedDragPans` | double-tap, swipe left | `index` 2, image moved |
| `secondFingerDropsTheSwipe` | drag 60 px, press a second finger, spread, release | `index` 2, `slideX` 0, scale grew |
| `tapTogglesControls` | tap, wait for the double-tap interval, tap | `controlsShown` flips each time |
| `controlsStayUp` | tap to show, wait 2600 ms | still shown |
| `noteTapKeepsControls` | tap inside a note box | bubble pinned, `controlsShown` unchanged |
| `desktopTouchUnchanged` | at 1280, tap, then swipe left by touch | `index` and `controlsShown` unchanged |

- [ ] **Step 2: Run** `ctest --preset dev -R "viewernav|phoneviewer"`. Expected: FAIL (`swipeCloses` undefined).
- [ ] **Step 3: Implement swiping.** `ViewerStage` gets a one-finger touch `DragHandler` (target null), enabled in compact while the image is at its first zoom, and always for video and blurred posts. The existing pan handler is off in compact at the first zoom. `Viewer` passes `touchDrag` to `swipe.feed(phase, dx, dy, true, Date.now())`, with `swipe.gain` 1 during a touch drag and 2 otherwise. A cancelled grab calls `cancelSwipe()`. On release, `swipeCloses(total dx, total dy)` calls `requestClose()`. The image does not follow a downward swipe.
- [ ] **Step 4: Implement tapping.** In compact one tap calls `toggleControls()`, with `exclusiveSignals: TapHandler.SingleTap | TapHandler.DoubleTap` so a double-tap only zooms. A tap on a video toggles the controls instead of playback (the bar has Play). Controls shown by a tap or a touch swipe have no timeout, except while a video plays. A touch swipe leaves the controls as they were. Mouse movement keeps today's behaviour.
- [ ] **Step 5: Drawer.** Set `interactive: Shell.compact && shell.ready && !Shell.viewerCovers`, so a swipe from the left edge changes the post.
- [ ] **Step 6: Run** `ctest --preset dev`. Expected: all pass, `viewerflight`, `noteslayer` and `videoplayback` included.
- [ ] **Step 7: Commit** "Viewer: swipe and tap by touch in the phone layout".

### Task 3: Viewer controls and details sheet

**Files:**
- Modify: `src/app/qml/viewer/ViewerChrome.qml`, `src/app/qml/viewer/VideoBar.qml`, `src/app/qml/viewer/TagPanel.qml`, `src/app/qml/viewer/DetailsPanel.qml`, `src/app/qml/Viewer.qml`
- Create: `src/app/qml/viewer/DetailsSheet.qml` (add to the QML module in `src/app/CMakeLists.txt`)
- Test: `tests/tst_phoneviewer.cpp`

**Interfaces:**
- Consumes: `BottomSheet`, `ContextMenu.show(item, x, y, items, callback)`.
- Produces: `DetailsSheet` with SidePanel's `post`, `tagGroups`, `fileSize` and its signals `tagActivated`, `openOriginalPost`, `openCopy`; `ViewerChrome` signal `moreClicked(var anchor)`; objectNames `viewerBar`, `viewerMore`, `detailsSheet`, `videoBar`.

- [ ] **Step 1: Write the failing tests:**
  - `barFits()` at 411 and 360: `outside()` and `smallTargets()` are empty for the chrome, and the back button and `viewerBar` do not overlap.
  - `moreMenuItems()`: ids are `["picker", "external", "edit", "link", "md5", "notes", "fullscreen", "remove"]` with a quick add album armed, developer mode on, notes present and source "favorites"; on a plain Gelbooru post, `["external", "edit", "link", "fullscreen"]`.
  - `detailsOpenAsSheet()`: the panel button opens `detailsSheet`, `reserved` stays 0, `Layers.closeTop()` closes it and `panelOpen` is false.
  - `wideningSwapsSheetForPanel()`: resize to 1280 with the sheet open; the sheet is closed, `panelOpen` is still true, `reserved` reaches `panelWidth`, and one `Layers.closeTop()` closes the viewer.
  - `tagHoldOpensMenu()`: holding a tag row shows Search, Append to search, Open in background.
  - `videoBarFits()` at 360: the timeline is at least 100 wide.
- [ ] **Step 2: Run** `ctest --preset dev -R phoneviewer`. Expected: the new tests FAIL.
- [ ] **Step 3: Icon bar.** In compact it holds album, favorite, download, details and ⋮, each 48. ⋮ opens a `ContextMenu` with the ids above, labelled "Choose album…", "Open booru page", "Edit on booru", "Copy booru link", "Copy MD5", "Notes" (checkable), "Fullscreen" (checkable) and "Remove from album" or "Remove from favorites" (danger, separator). They call `toggleAlbum(true)`, `openExternal(false)`, `openExternal(true)`, `copyLink()`, `copyMd5()`, `toggleNotes()`, `toggleFullscreen()` and `removeCurrent()`. The hover zones and edge buttons are off in compact.
- [ ] **Step 4: Details.** `reserved` is 0 in compact, `SidePanel` is closed there and `DetailsSheet` shows the same two panels. Tag rows and post links are at least 48 high in compact, and press-and-hold opens the tag menu.
- [ ] **Step 5: Bottom controls.** `VideoBar` in compact hides the volume slider (mute stays), is `parent.width - 24` wide, and its timeline fills the space left. Video bar and zoom readout add `SafeArea.margins.bottom`.
- [ ] **Step 6: Run** `ctest --preset dev`. Expected: all pass.
- [ ] **Step 7: Commit** "Viewer: phone icon bar, details sheet and video bar".

### Task 4: Favorites and album pages

**Files:**
- Modify: `src/app/qml/collections/CollectionView.qml` (header column)
- Test: `tests/tst_phonelayout.cpp`

- [ ] **Step 1: Write the failing test** `collectionPagesFit()` for Favorites and for an album with an 80-character name, at 411 and 360: `outside()` and `smallTargets()` are empty, and the title is at least 120 wide.
- [ ] **Step 2: Run** `ctest --preset dev -R phonelayout`. Expected: FAIL.
- [ ] **Step 3: Implement:** in compact the header's side margin is 12 instead of 26, and "Delete album" is an `IconButton` (`trash`, same label and dialog). `SearchRow` already shows the sidebar button; do not add a second one.
- [ ] **Step 4: Run** the same command. Expected: PASS.
- [ ] **Step 5: Commit** "Albums and favorites: fit the phone layout".

### Task 5: Long-press menus and sidebar rows

**Files:**
- Modify: `src/app/qml/collections/CollectionCard.qml`, `src/app/qml/sidebar/AlbumRow.qml`, `src/app/qml/sidebar/NavRow.qml`, `src/app/qml/sidebar/Sidebar.qml` (`albumRowPitch`)
- Test: `tests/tst_phonelayout.cpp`

**Interfaces:**
- Consumes: existing signals `CollectionCard.menuRequested(x, y)`, `AlbumRow.contextRequested(x, y)`, `NavRow.contextRequested(x, y)`.

- [ ] **Step 1: Write the failing tests:** `holdOpensMenuOnly()` for a card and an album row: after `hold()`, the menu signal fired once and `activated` never. `holdThenLiftOnViewRow()`: hold and lift without moving gives `contextRequested` once and no `activated`; hold then move 60 down gives `dragMoved` and no menu. `rowsAreTouchSize()`: AlbumRow and NavRow are 48 high in compact and 33 at 1280, and a closable row's close button is visible without hover in compact.
- [ ] **Step 2: Run** `ctest --preset dev -R phonelayout`. Expected: FAIL.
- [ ] **Step 3: Implement.** Holds work by touch at any width for cards and album rows. `NavRow` opens its menu on release when a held row was not moved, because a held row can also be dragged. Row height is `Math.max(33, Theme.touchTarget)` and `albumRowPitch` is that plus 2. Card hover buttons are hidden in compact; the menu has both actions. Move up and Move down already are in the album row's menu.
- [ ] **Step 4: Run** `ctest --preset dev`. Expected: all pass, `sidebarrows` included.
- [ ] **Step 5: Commit** "Sidebar and cards: long-press menus, touch-size rows".

### Task 6: Albums and Saved searches pages

**Files:**
- Modify: `src/app/qml/pages/AlbumsPage.qml`, `src/app/qml/pages/SavedPage.qml`, `src/app/qml/collections/CoverEditor.qml`, `src/app/qml/collections/ImportDownloadSheet.qml`, `src/app/qml/explore/DownloadSheet.qml`
- Test: `tests/tst_phonelayout.cpp`

- [ ] **Step 1: Write the failing tests:** `albumsPageFits()` and `savedPageFits()` at 411 and 360, normal and while selecting: `outside()` and `smallTargets()` empty, two columns, the last card fully above the bottom safe area when scrolled to the end. `selectFromMenu()`: the card menu's "Select" starts a selection with that card, and a tap on another card adds it. `dialogsFit()` at 360: cover editor, import sheet, download sheet, create, delete and type dialogs have nothing `outside()`.
- [ ] **Step 2: Run** `ctest --preset dev -R phonelayout`. Expected: FAIL.
- [ ] **Step 3: Implement for compact:** page margins 12; `columns` is `Math.max(2, Math.floor(width / 168))` (1280 keeps `/ 190`); tool rows are 48 high; the Albums tools are search, sort, a `plus` button ("Create album") and ⋮ with "Import download…"; "Deselect all" is hidden, since ✕ does the same; the card menu gains `{ id: "select", label: "Select", icon: "check" }` after Open. Dialog content that is too wide wraps to a second line.
- [ ] **Step 4: Run** the same command. Expected: PASS.
- [ ] **Step 5: Commit** "Albums and saved searches: phone layout".

### Task 7: Settings as section screens

**Files:**
- Modify: `src/app/qml/pages/SettingsPage.qml`, `src/app/qml/pages/BoorusSection.qml`
- Test: `tests/tst_phonesettings.cpp` (create; link like Task 1)

**Interfaces:**
- Produces: `SettingsPage.openSection: string` ("" is the list); objectNames `settingsList`, `settingsBack`.

- [ ] **Step 1: Write the failing tests:**
  - `listFirst()`: all sections are listed, "Keyboard shortcuts" last, each row 48 high, no section content visible.
  - `openAndBack()`: tapping Viewer shows only that section, its name as the page title and `settingsBack`; `settingsBack` returns to the list, and so does `Layers.closeTop()`.
  - `paramsOpenSection()`: `params = { section: "blacklist" }` opens Blacklist directly.
  - `searchFindsRows()`: "thumbnail" from the list shows the matching row; clearing it returns to the list.
  - `sectionsFit(section)`, one data row per section, at 411 and 360, with an 80-character workspace name: `outside()` and `smallTargets()` empty.
  - `labelsAboveControls()`: in the Viewer section each control's top is at or below its label's bottom.
  - `wideningKeepsSection()`: with Backup open, resize to 1280; the desktop page shows with `activeSection` "backup" and `Layers.depth` is 0.
  - `desktopUnchanged()` at 1280: section nav 180 wide, search field 260 wide, control right of its label.
- [ ] **Step 2: Run** `ctest --preset dev -R phonesettings`. Expected: FAIL.
- [ ] **Step 3: Implement the screens.** In compact the section nav is replaced by the list, and a `Section` is visible only when it is `openSection` or a search matches it. The header has the sidebar button or `settingsBack`, then the title; the search field is a full-width second row on the list and during a search. An open section pushes `Layers.push(page, () => page.openSection = "")` and removes it on close, on widening and on destruction. Widening calls `jumpTo` for the open section. No scroll animation in compact.
- [ ] **Step 4: Implement the rows.** In compact `SettingRow`, `ShortcutRow` and BoorusSection's `FieldRow` stack the label and hint above the control, left-aligned with 8 between; text fields fill the width. BoorusSection's fixed 320, 240 and 200 widths become `Math.min(<that>, available width)`. Its 28 and 30 high buttons use `Math.max(<that>, Theme.touchTarget)`. "Make default" moves to a second line. `BlacklistField`'s suggestions stay inside the window.
- [ ] **Step 5: Run** `ctest --preset dev`. Expected: all pass.
- [ ] **Step 6: Commit** "Settings: sections as screens in the phone layout".

### Task 8: Whole-app pass, docs and merge

**Files:**
- Modify: `docs/features/phone-layout.md`, `docs/NATIVE-PLAN.md`, `zensical.toml` (nav entry for this plan after "Phone layout plan")

- [ ] **Step 1: Safe area test** `insetsAreClear()` in `tst_phonelayout.cpp`: with `SafeArea.additionalMargins` top 50 and bottom 24 on the window content, no control of the viewer, a sheet, Albums or Settings lies in those bands.
- [ ] **Step 2: Remaining screens test** `restOfAppFits()` at 411 and 360: Explore with filters sheet and album picker, the drawer, workspace picker, task list and a toast have nothing `outside()`. Fix what fails in its own file.
- [ ] **Step 3: Look at every screen:** run `PANBOORU_SHOT_DIR=<scratch dir> ctest --preset dev -R phone` and read each PNG at 411 and 360 for overlap, cut-off text and uneven spacing. Offscreen rendering is in software, so squircle and blur effects may be missing.
- [ ] **Step 4: Docs.** In `phone-layout.md` update the status note and correct what was built differently: tap and swipe rules, the ⋮ items, "Select" in card menus. State that touch feel has not been tried on a phone.
- [ ] **Step 5: Run** `cmake --build --preset dev && ctest --preset dev` and `ctest --preset asan` after building it. Expected: all pass, no sanitizer reports.
- [ ] **Step 6: Commit** "Docs: phone layout as built", then finish with superpowers:finishing-a-development-branch. If merging into `native` would touch files with other sessions' uncommitted edits, stop and tell the owner.
- [ ] **Step 7: Tell the owner what to check:** `tools/dev/reload`, narrow the window to about 411, and look at the viewer bar, details sheet, Albums and Settings. Swipes need a touch screen.
