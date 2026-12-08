# Phone Layout Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The app switches to a compact, touch-friendly layout below 700 logical pixels of window width, with Android Back wired to the existing layers and history, and the desktop layout unchanged above that width.

**Architecture:** One adaptive QML UI. `Shell.compact` (width only) is the single switch every component reads; `Theme` picks compact sizes from it. The sidebar moves into a `Drawer`, a shared `BottomSheet` replaces side panels and wide popovers, and touch input maps onto the existing click, selection and zoom logic instead of adding parallel logic.

**Tech Stack:** Qt 6.12 Quick / Controls Basic, C++20, Qt Test. Android via the `android` preset.

**Spec:** `docs/features/phone-layout.md`. Out of scope here (own plan later): the spec's "Platform gaps (Android, not layout)" section (MediaStore downloads, backup through the file picker, lifecycle).

## Global Constraints

- Breakpoint: `Shell.compact` is true when the window is narrower than **700** logical pixels; it depends on width only, never `Qt.platform.os`.
- Touch-target minimum in compact: **48** logical pixels for anything tappable.
- At widths of 700 and above nothing may move or change: every task ends with a desktop-width check.
- Main window `minimumWidth` drops from 640 to **360**; nothing else changes on desktop.
- No Forward control on touch; a mouse Forward button keeps working.
- Drag onto albums stays enabled at desktop width; in compact it is replaced by Add to album.
- Ported core logic (`src/core`) is not changed; touch maps onto existing functions.
- Never use a middle dot as a separator in UI text.
- Build and tests: `cmake --build --preset dev && ctest --preset dev`; QML checks: `tools/dev/reload`, then narrow the window below 700; Android: `cmake --build --preset android`, `adb install -r build/android/src/app/android-build/panbooru.apk`.
- Commit at the end of each task with only that task's files.

## Review Focus

- Crossing the breakpoint while something is open (viewer, drawer, popover, sheet, settings section) must leave a consistent screen: nothing stranded open in the wrong layout. Pinned by the resize checks in Tasks 3, 4 and 8.
- Back with the on-screen keyboard up closes the keyboard first (Android does this before the app sees Back); the app must not also go back. Pinned in Task 2's emulator check.
- Long-press while scrolling the gallery must not start selection (a moving finger is a scroll). Pinned in Task 6.
- A swipe on a zoomed-in image pans instead of changing posts. Pinned by `swipeIgnoredWhenZoomed` in Task 7.
- Text fields inside sheets and the drawer stay above the on-screen keyboard (search field, blacklist editor, Gelbooru credentials). Pinned in Tasks 5 and 9.

---

### Task 1: The compact switch

**Files:**
- Modify: `src/app/qml/shell/Shell.qml` (new properties near `sidebarVisible`)
- Modify: `src/app/qml/Theme.qml` (sizes section, lines 27-34)
- Modify: `src/app/qml/Main.qml:10` (`minimumWidth`)
- Test: `tests/tst_shellnavigation.cpp`

**Interfaces:**
- Produces: `Shell.compactBreakpoint: int` (700), `Shell.compact: bool` (`window !== null && window.width < compactBreakpoint`), `Theme.touchTarget: int` (48 in compact, 0 otherwise; components use `Math.max(theirHeight, Theme.touchTarget)`), `Theme.rowHeight` becomes 120 in compact (190 otherwise).

- [ ] **Step 1: Write the failing tests** in `tst_shellnavigation.cpp`. The driver gets a `window` stub (`QtObject { property real width: 1280 }`) assigned to `Shell.window`; add scenarios returning `String(Shell.compact)` after setting widths:

```cpp
void compactByWidth() { QCOMPARE(run("compactByWidth"), "false true false"); } // 1280, 699, 700
void compactWithoutWindow() { QCOMPARE(run("compactWithoutWindow"), "false"); }
```

- [ ] **Step 2: Run** `ctest --preset dev -R shellnavigation`. Expected: FAIL (`compact` undefined).
- [ ] **Step 3: Implement** the two `Shell` properties, `Theme.touchTarget` and the compact `Theme.rowHeight`, and set `Main.qml` `minimumWidth: 360`.
- [ ] **Step 4: Run** `ctest --preset dev -R shellnavigation`. Expected: PASS.
- [ ] **Step 5: Desktop check:** `tools/dev/reload`; at 1280 wide the gallery rows look as before; dragging the window to about 400 wide shows smaller gallery rows (the rest is still desktop layout, expected at this stage).
- [ ] **Step 6: Commit** `Shell.qml Theme.qml Main.qml tst_shellnavigation.cpp`.

### Task 2: Android Back

**Files:**
- Modify: `src/app/mousenavigation.h`, `src/app/mousenavigation.cpp`
- Modify: `src/app/qml/AppShell.qml:93-101` (the `MouseNavigation` block)
- Test: `tests/tst_mousenavigation.cpp`

**Interfaces:**
- Produces: `MouseNavigation.backAvailable: bool` (Q_PROPERTY, default false). A `Qt::Key_Back` key press on the window emits `back()` and is consumed only when `backAvailable` is true; otherwise it passes through untouched (Android then backgrounds the app). Mouse buttons are unaffected by `backAvailable`.
- Consumes: `Layers.depth`, `Shell.canGoBack`.

- [ ] **Step 1: Write the failing tests** in `tst_mousenavigation.cpp`, sending `QKeyEvent(QEvent::KeyPress, Qt::Key_Back, Qt::NoModifier)` to the window:

```cpp
void androidBackWhenAvailable();   // backAvailable=true: one back() emitted, event accepted
void androidBackPassesThrough();   // backAvailable=false: no back(), event not consumed
void mouseBackIgnoresAvailability(); // backAvailable=false: Qt::BackButton still emits back()
```

- [ ] **Step 2: Run** `ctest --preset dev -R mousenavigation`. Expected: FAIL (no `backAvailable`).
- [ ] **Step 3: Implement** the property and the `Key_Back` branch in `eventFilter`; update the class comment. In `AppShell.qml` bind `backAvailable: Layers.depth > 0 || Shell.canGoBack`.
- [ ] **Step 4: Run** `ctest --preset dev`. Expected: all pass.
- [ ] **Step 5: Emulator check:** build and install the APK. Open a post in the viewer, Back closes it; open a second search and Back returns to the first; at the first screen Back sends the app to the background. With the search field focused and the keyboard up, Back only closes the keyboard.
- [ ] **Step 6: Commit** `mousenavigation.h mousenavigation.cpp AppShell.qml tst_mousenavigation.cpp`.

### Task 3: Android window: no title bar, edge to edge

**Files:**
- Create: `src/app/android/AndroidManifest.xml` (copy of the one Qt generates in `build/android/src/app/android-build/AndroidManifest.xml`, with `android:theme="@style/PanbooruTheme"` on the activity)
- Create: `src/app/android/res/values/styles.xml`
- Modify: `src/app/qml/AppShell.qml` (content padded by `SafeArea.margins`)

**Interfaces:**
- Produces: the `AppShell` content area excludes the system bars on Android; on desktop `SafeArea.margins` are 0, so nothing moves.

- [ ] **Step 1: Write `styles.xml`:** `PanbooruTheme` with parent `android:Theme.DeviceDefault.NoActionBar`, transparent status and navigation bars, `android:windowLightStatusBar` false, window background `#0c0d10` (`Theme.background`).
- [ ] **Step 2: Add the manifest** (keep Qt's generated content, including its permissions and `QtActivity` meta-data; only the theme changes).
- [ ] **Step 3: Pad** `AppShell`'s top-level content by `SafeArea.margins` (top, bottom, left, right); the viewer host keeps full-screen extent and pads only its chrome.
- [ ] **Step 4: Emulator check:** no "Panbooru" title bar; the clock and gesture bar sit over the app's dark background; no control is under the status bar or the gesture bar; rotating keeps that true.
- [ ] **Step 5: Desktop check:** `tools/dev/reload`; nothing moved.
- [ ] **Step 6: Commit** the three files.

### Task 4: Sidebar in a drawer

**Files:**
- Modify: `src/app/qml/shell/Shell.qml`
- Modify: `src/app/qml/AppShell.qml:103-139` (the `RowLayout`)
- Create: `src/app/qml/components/MenuButton.qml`
- Modify: the top rows of `pages/ExplorePage.qml` (via `explore/SearchRow.qml`), `pages/AlbumsPage.qml`, `pages/SavedPage.qml`, `pages/SettingsPage.qml`, `collections/CollectionView.qml` (album and favorites pages)
- Test: `tests/tst_shellnavigation.cpp`

**Interfaces:**
- Produces: `Shell.drawerOpen: bool`, `Shell.openDrawer()`, `Shell.closeDrawer()`. `toggleSidebar()` toggles the drawer when `compact`. `go()`, `newSearch()`, `activateView()`, `activateAlbum()`, `openAlbumPage()` call `closeDrawer()`. `MenuButton { }`: a ☰ icon button, `visible: Shell.compact`, size `Theme.touchTarget`, calls `Shell.openDrawer()`.

- [ ] **Step 1: Write the failing tests** (driver sets compact width 400 first):

```cpp
void navigationClosesDrawer() { QCOMPARE(run("navigationClosesDrawer"), "true false"); } // open, then go("settings")
void toggleSidebarCompact() { QCOMPARE(run("toggleSidebarCompact"), "true true false"); } // drawerOpen, sidebarVisible unchanged, drawerOpen
```

- [ ] **Step 2: Run** `ctest --preset dev -R shellnavigation`. Expected: FAIL.
- [ ] **Step 3: Implement** the `Shell` additions. In `AppShell`, show the `Sidebar` in the row when not compact (as today) and inside a left `Drawer` (width `Math.min(parent.width * 0.85, 360)`, edge drag enabled, `open`/`close` bound to `Shell.drawerOpen`, pushes itself on `Layers` while open) when compact. Leaving compact closes the drawer.
- [ ] **Step 4: Add `MenuButton`** at the left of each listed page's top row.
- [ ] **Step 5: Run** `ctest --preset dev`. Expected: all pass.
- [ ] **Step 6: Checks:** narrow desktop window: ☰ opens the drawer, swiping from the left edge opens it, picking a search or Settings closes it, Escape closes it; widening while it is open shows the normal sidebar and no drawer. At 1280 nothing moved. Emulator: same with Back.
- [ ] **Step 7: Commit.**

### Task 5: Bottom sheet, popovers, dialogs and menus in compact

**Files:**
- Create: `src/app/qml/components/BottomSheet.qml`
- Modify: `src/app/qml/components/Popover.qml`, `components/PbDialog.qml`, `components/ContextMenu.qml`

**Interfaces:**
- Produces: `BottomSheet { title: string; open(); close(); default content }`: full-width `Popup` anchored to the bottom, max height 85% of the window, scrolls its content, closes on scrim tap, on dragging the handle down and through `Layers`; keeps its content above the on-screen keyboard (`Qt.inputMethod.keyboardRectangle`). `Popover` presents its child in a `BottomSheet` when `Shell.compact` and its implicit width exceeds the window width minus 32; callers do not change. `PbDialog` width in compact: window width minus 32. `ContextMenu` row height `Math.max(current, Theme.touchTarget)`. Tooltips do not show in
  compact; any control whose only explanation is its tooltip gets a visible label or menu text in
  compact.

- [ ] **Step 1: Write `BottomSheet.qml`.**
- [ ] **Step 2: Wire** `Popover`, `PbDialog`, `ContextMenu` as above, and turn tooltips off in
  compact (the 9 files using `ToolTip`/`Tooltip`), adding labels where a tooltip was the only text.
- [ ] **Step 3: Checks (narrow desktop and emulator):** the album picker (a wide popover) opens as a sheet; the blacklist editor dialog fits the width and its field stays above the keyboard; the tile context menu rows are 48 high. At 1280 all three look as before.
- [ ] **Step 4: Commit.**

### Task 6: Explore: search row, filters sheet, gallery touch

**Files:**
- Modify: `src/app/qml/explore/SearchRow.qml`
- Create: `src/app/qml/explore/FiltersSheet.qml`
- Modify: `src/app/qml/explore/GalleryTile.qml:188-211`, `src/app/qml/explore/Gallery.qml:575-600`
- Modify: `src/app/selectioncontroller.h`, `src/app/selectioncontroller.cpp`
- Test: `tests/tst_selection.cpp`

**Interfaces:**
- Produces: `Selection.galleryTouch(key: string, id: string, orderedIds: list<string>, longPress: bool) -> string` ("open" | "select"): a tap is `galleryClick` with no modifiers; a long-press is `{ctrl: true}` when no selection is active and `{shift: true}` (range) when one is. `GalleryTile` signal `longPressed()`. `FiltersSheet` (a `BottomSheet`) holds the rating, date, sort and media controls and Gallery options, editing the same `SearchRow` draft properties the desktop buttons edit.
- Consumes: `BottomSheet` (Task 5), `MenuButton` (Task 4).

- [ ] **Step 1: Write the failing tests** in `tst_selection.cpp` against a `SelectionController` instance:

```cpp
void touchTapOpens();            // no selection: galleryTouch(k, "b", {a,b,c}, false) == "open"
void touchLongPressSelects();    // no selection: longPress on "b" -> "select", selectedIds == {b}
void touchTapTogglesWhileSelecting(); // after longPress "b": tap "c" -> "select", ids {b,c}; tap "b" -> ids {c}
void touchLongPressRanges();     // after longPress "a": longPress "c" -> ids {a,b,c}
```

- [ ] **Step 2: Run** `ctest --preset dev -R selection`. Expected: FAIL (no `galleryTouch`).
- [ ] **Step 3: Implement `galleryTouch`** in `SelectionController` (maps to `galleryClick`; no change in `src/core`).
- [ ] **Step 4: Run** `ctest --preset dev -R selection`. Expected: PASS.
- [ ] **Step 5: Gallery touch.** `GalleryTile`: `onPressAndHold` emits `longPressed()` (a press that moved more than the platform drag threshold is a scroll and never long-presses). In compact, `Gallery` routes taps and long-presses through `Selection.galleryTouch`; tile hover action buttons are hidden; the blacklisted tile's eye reveals on tap; `dragEnabled` is false.
- [ ] **Step 6: Selection bar.** In compact the selection bar shows favorite, Add to album (the existing album picker), download, remove, select all, and a ⋮ with the remaining `_menuItems` entries, each with a touch-size target.
- [ ] **Step 7: Search row.** In compact: `MenuButton`, the field at full width, save-search, and a filters button at the field's right edge that opens `FiltersSheet`; the rating, date, sort, media and Gallery options buttons are hidden. Autocomplete stays above the keyboard and a tapped suggestion inserts like Enter.
- [ ] **Step 8: Checks (emulator):** about three tiles per row in portrait; tap opens the viewer; long-press selects, taps toggle, a second long-press selects a range; flinging the gallery never selects; Add to album from the selection bar adds the posts; a search with rating and sort set from the sheet returns the same results as on desktop. Desktop at 1280: Ctrl/Shift-click, hover buttons and drag to sidebar albums all work as before.
- [ ] **Step 9: Commit.**

### Task 7: Viewer touch

**Files:**
- Modify: `src/app/viewerlogic.h`, `src/app/viewerlogic.cpp`
- Modify: `src/app/qml/Viewer.qml`, `src/app/qml/viewer/ViewerChrome.qml`, `src/app/qml/viewer/ViewerStage.qml:325-345`, `viewer/SidePanel.qml`
- Test: `tests/tst_viewernav.cpp`

**Interfaces:**
- Produces: `ViewerLogic.swipeAction(dx: real, dy: real, zoomed: bool) -> string`: "next" when `dx <= -80` and `|dx| > 1.5 * |dy|`; "previous" when `dx >= 80` likewise; "close" when `dy >= 120` and `dy > 1.5 * |dx|`; otherwise, and always when `zoomed`, "none".
- Consumes: `Viewer.move(delta)`, `Viewer.requestClose()`, `zoom.atBaseline` (zoomed is `!zoom.atBaseline`), `BottomSheet` (Task 5).

- [ ] **Step 1: Write the failing tests** in `tst_viewernav.cpp`:

```cpp
void swipeLeftIsNext()        { QCOMPARE(logic.swipeAction(-100, 10, false), "next"); }
void swipeRightIsPrevious()   { QCOMPARE(logic.swipeAction(100, -10, false), "previous"); }
void swipeDownCloses()        { QCOMPARE(logic.swipeAction(5, 150, false), "close"); }
void shortSwipeIsNothing()    { QCOMPARE(logic.swipeAction(-60, 0, false), "none"); }
void diagonalIsNothing()      { QCOMPARE(logic.swipeAction(-100, 90, false), "none"); }
void swipeIgnoredWhenZoomed() { QCOMPARE(logic.swipeAction(-200, 0, true), "none"); }
```

- [ ] **Step 2: Run** `ctest --preset dev -R viewernav`. Expected: FAIL.
- [ ] **Step 3: Implement** `swipeAction`.
- [ ] **Step 4: Run** `ctest --preset dev -R viewernav`. Expected: PASS.
- [ ] **Step 5: Wire touch in compact:** a single tap toggles `controlsShown` (pointer-activity fading stays for mouse); a drag that ends classifies through `swipeAction` and calls `move(1)`, `move(-1)` or `requestClose()`; existing pinch, pan and double-tap stay. Icon bar targets are touch size; favorite, remove and quick-add (keyboard-only today) are in an icon-bar ⋮. Details and tag panels open in a `BottomSheet` instead of the side panel.
- [ ] **Step 6: Checks (emulator):** swipe through several posts both ways; swipe down closes back to the gallery tile; zoomed in, a horizontal drag pans; double-tap zooms; video controls work by touch; details open as a sheet. Desktop at 1280: hover zones, edge buttons and side panel as before.
- [ ] **Step 7: Commit.**

### Task 8: Collections, saved searches and sidebar rows

**Files:**
- Modify: `src/app/qml/pages/AlbumsPage.qml`, `collections/CollectionView.qml`, `collections/CollectionCard.qml`, `pages/SavedPage.qml`, `sidebar/NavRow.qml`, `sidebar/Sidebar.qml` (album row menu, lines 377-440)

**Interfaces:**
- Consumes: `Shell.compact`, `Theme.touchTarget`, `ContextMenu.show(item, x, y, items, callback)`.

- [ ] **Step 1: Long-press menus:** every place that opens a `ContextMenu` on right-click also opens it on `pressAndHold` at the press point (cards, saved-search rows, sidebar view and album rows).
- [ ] **Step 2: Reorder:** where rows reorder by dragging (sidebar albums, `Sidebar.moveAlbum`), compact adds Move up and Move down to the row's menu and disables the drag.
- [ ] **Step 3: Reflow:** in compact the albums grid and collection pages fit the width with `Theme.touchTarget` rows; nothing scrolls sideways at 360 wide.
- [ ] **Step 4: Checks:** at 360 on desktop and on the emulator, every album, favorites and saved-search action reachable by right-click on desktop is reachable by long-press; reordering albums works through the menu; resizing across 700 with a menu open closes it cleanly. Desktop at 1280 unchanged.
- [ ] **Step 5: Commit.**

### Task 9: Settings as section screens

**Files:**
- Modify: `src/app/qml/pages/SettingsPage.qml` (navigation column at lines 255-295, content `Flickable` at 296)

**Interfaces:**
- Produces: in compact, `activeSection === ""` shows the list of sections (touch-size rows); choosing one shows only that section with a back arrow; the open section pushes itself on `Layers`, so Back and Escape return to the list. Section content lays labels above controls. In compact the Keyboard shortcuts section is listed last.
- Consumes: `MenuButton` (Task 4), `Layers`.

- [ ] **Step 1: Implement** the compact list and section screens; opening Settings at a section (`Router` params `section`, as `AppShell` does at start-up) opens that section directly.
- [ ] **Step 2: Checks (emulator):** every section opens, scrolls and returns with Back; the Gelbooru user ID and API key fields stay above the keyboard; Validate is reachable. Widening past 700 with a section open shows the desktop Settings on that section. Desktop at 1280 unchanged.
- [ ] **Step 3: Commit.**

### Task 10: Whole-app pass and docs

**Files:**
- Modify: `AGENTS.md` (Android section: checking the phone layout by narrowing the window)
- Modify: `docs/features/phone-layout.md` (add screenshots under `docs/features/img/phone-layout-*.png`)

- [ ] **Step 1: Walk the app at 360 wide on desktop and on the emulator:** workspaces (picker, create, switch), new search with OR groups and autocomplete, viewer, albums, favorites, saved searches, tasks in the drawer, every Settings section, backup screens (they may not work yet on Android; that is the platform plan), toasts. Note anything unreachable and fix it in the owning file.
- [ ] **Step 2: Walk the same at 1280:** nothing moved compared to before Task 1.
- [ ] **Step 3: Run** `cmake --build --preset dev && ctest --preset dev` and `cmake --build --preset android`. Expected: all tests pass, APK builds.
- [ ] **Step 4: Screenshots** of the gallery, drawer, viewer and settings list from the emulator into `docs/features/img/`, referenced from the design doc.
- [ ] **Step 5: Commit.**
