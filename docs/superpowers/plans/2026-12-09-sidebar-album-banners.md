# Sidebar Album Banners Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Album rows in the desktop sidebar show their cover as a full-row banner, and every sidebar row sits on one tighter left grid.

**Architecture:** Grid numbers become `Theme` tokens that `NavRow`, `Sidebar` and the mockup kit read. Album rows move from `NavRow` to a new `sidebar/AlbumBanner.qml` with the same signals, so `Sidebar.qml` swaps the delegate and keeps its handlers. A new Qt Test loads the real `Panbooru` module offscreen to check geometry and banner states.

**Tech Stack:** Qt 6 QML (Qt Quick), Qt Test, CMake.

**Spec:** `docs/superpowers/specs/2026-12-09-sidebar-album-banners-design.md`

## Global Constraints

- Grid (row coordinates): icon column x 6, 30 wide, 15 px icons centred; text at x 44. Sidebar list inset 8 (was 10): icons 14 px from the sidebar edge.
- Album banner: 42 px tall, 4 px apart, radius 9, cover cropped to fill.
- Scrim (sidebar color `#101115`, alpha at left / middle / right): rest 0.90 / 0.60 / 0.25; hover 0.90 / 0.50 / 0.15; active 0.90 / 0.40 / 0.06.
- Name: `Theme.fontSize`, `#d6d9e0`; active white (`#ffffff`) and `Font.DemiBold`. Active outline 1 px `#c4d0e4`. Temporary: dashed outline `#8a93a3`. Drop target: fill `#34465a` at 0.7 over the banner, outline `#90a9c5`. No cover: fill `#1b1e25`, album icon (`book-image`, 15, `#6e7482`) centred in the icon column.
- Views and destinations stay 33 px tall.
- No middle dot ("·") in any UI text. Dev preset builds with `-Werror`.
- Verify with tests and `tools/dev/reload`; no computer use. Commit only the files each task touches.

## Review Focus

1. Long album names: the name elides before the close button and never runs under it. (Task 3 test `longNameElides`.)
2. Cover not loaded yet or failed to load: the row still reads as a row (dark fill, name legible), not a transparent hole. (Task 3 test `coverFailedShowsFallback`.)
3. Blacklisted cover: the banner shows blurred, never sharp. (Task 3 test `blacklistedCoverBlurs`.)
4. A drag held over an active album: the drop look wins over the active look. (Task 3 test `dropTargetBeatsActive`.)
5. Compact (phone) drawer: rows use the same grid, nothing clipped at the narrower fixed width. (Task 2 test `gridHoldsAtCompactWidth`.)

---

### Task 1: Mockup renderer runs again, and stays tested

The renderer crashed on every mockup since controllers take their backend from the engine's `AppContext`. The fix in `tools/mockups/render.cpp` (scratch `Backend` in a `QTemporaryDir`, `ApiBridge`, `AppContext::attach(view.engine(), &context)`) is already in the working tree; this task adds a test and commits it with the design files.

**Files:**
- Modify: `tools/mockups/render.cpp` (already changed)
- Modify: `tools/mockups/CMakeLists.txt`
- Add: `docs/features/mockups/sidebar-albums/rows.qml`, `docs/features/mockups/sidebar-albums/Dashed.qml`, `docs/features/img/sidebar-albums-rows.png`, the spec, this plan

**Interfaces:**
- Produces: ctest entry `mockup_render`.

- [ ] **Step 1: Register the smoke test** in `tools/mockups/CMakeLists.txt`: `add_test(NAME mockup_render COMMAND panbooru-mockup ${PROJECT_SOURCE_DIR}/docs/features/mockups/sidebar-albums/rows.qml ${CMAKE_CURRENT_BINARY_DIR}/mockup_render.png)` with `ENVIRONMENT QT_QPA_PLATFORM=offscreen`. If tools are built outside the tests' `if(BUILD_TESTING)` scope, put it inside the same guard the tests use.
- [ ] **Step 2: Check it would have caught the crash:** `git stash push tools/mockups/render.cpp && cmake --build --preset dev --target panbooru-mockup && ctest --preset dev -R mockup_render` → FAIL (SIGSEGV). Then `git stash pop`.
- [ ] **Step 3: Run with the fix:** `cmake --build --preset dev && ctest --preset dev -R mockup_render` → PASS.
- [ ] **Step 4: Commit** the renderer, CMake, mockup files, rendered PNG, spec and plan: `git commit -m "Mockups: give the renderer a scratch backend; sidebar album designs"`.

### Task 2: One left grid for the sidebar

**Files:**
- Modify: `src/app/qml/Theme.qml` (tokens next to `sidebarWidth`)
- Modify: `src/app/qml/sidebar/NavRow.qml`
- Modify: `src/app/qml/sidebar/Sidebar.qml` (ColumnLayout margin at line ~146, brand row ~160, New search ~254, ALBUMS header ~355)
- Modify: `docs/features/mockups/kit/MockSidebar.qml`
- Create: `tests/tst_sidebarrows.cpp`
- Modify: `tests/CMakeLists.txt`

**Interfaces:**
- Produces: `Theme.sidebarInset: 8`, `Theme.navIconX: 6`, `Theme.navIconSlot: 30`, `Theme.navTextX: 44` (all `readonly property int`). `NavRow` exposes `readonly property Item iconItem` and `readonly property Item labelItem` for tests. `NavRow` loses `coverSource`/`coverBlurred` (only album rows used them; Task 4 moves those rows to `AlbumBanner`).
- Produces (test helper inside `tst_sidebarrows.cpp`): `QQuickItem *make(const QByteArray &qml)` that builds the component in an engine with a scratch `Backend` + `AppContext` attached (as `render.cpp` does) and `QT_QPA_PLATFORM=offscreen`; `qreal xIn(QQuickItem *item, QQuickItem *row)` = `item->mapToItem(row, {0,0}).x()`.

- [ ] **Step 1: Link the test to the QML plugin.** In `tests/CMakeLists.txt`, after the loop: `target_link_libraries(tst_sidebarrows PRIVATE panbooru_appplugin Qt6::Quick)`; the test calls `Q_IMPORT_QML_PLUGIN(PanbooruPlugin)`.
- [ ] **Step 2: Write the failing tests** in `tst_sidebarrows.cpp`:

```cpp
void navRowGrid() {
    auto *row = make("import Panbooru\nNavRow { width: 221; label: \"Favorites\"; iconName: \"heart\" }");
    auto *icon = row->property("iconItem").value<QQuickItem *>();
    auto *label = row->property("labelItem").value<QQuickItem *>();
    QCOMPARE(xIn(icon, row) + icon->width() / 2, 6 + 30 / 2.0);
    QCOMPARE(xIn(label, row), 44.0);
    QCOMPARE(row->height(), 33.0);
}
void gridHoldsAtCompactWidth() {   // narrowest drawer width the shell uses
    auto *row = make("import Panbooru\nNavRow { width: 180; label: \"A very long saved search name\"; iconName: \"saved\" }");
    auto *label = row->property("labelItem").value<QQuickItem *>();
    QCOMPARE(xIn(label, row), 44.0);
    QVERIFY(xIn(label, row) + label->width() <= row->width());
}
void themeTokens() {
    auto *t = make("import Panbooru\nimport QtQuick\nItem { property int a: Theme.sidebarInset; property int b: Theme.navIconX; property int c: Theme.navIconSlot; property int d: Theme.navTextX }");
    QCOMPARE(t->property("a").toInt(), 8); QCOMPARE(t->property("b").toInt(), 6);
    QCOMPARE(t->property("c").toInt(), 30); QCOMPARE(t->property("d").toInt(), 44);
}
```
- [ ] **Step 3: Run:** `cmake --build --preset dev && ctest --preset dev -R sidebarrows --output-on-failure` → FAIL (`Theme.sidebarInset` undefined / `iconItem` missing).
- [ ] **Step 4: Implement.** Theme tokens. `NavRow`: content `Row` replaced by the icon centred in a slot at `Theme.navIconX`, `Theme.navIconSlot` wide, and the label at `Theme.navTextX`, width up to the close button; drop the cover slot; check the compact drawer width in `Shell`/`AppShell` and use it in `gridHoldsAtCompactWidth` if it differs from 180. `Sidebar.qml`: ColumnLayout `leftMargin: Theme.sidebarInset`; brand row left edge on `Theme.navIconX`; New search icon centred in the same slot, text at `Theme.navTextX` (its 18 px plus icon stays 18); ALBUMS header `Layout.leftMargin: Theme.navIconX`. `MockSidebar.qml`: same margins.
- [ ] **Step 5: Run** `ctest --preset dev` → all PASS, then `tools/dev/reload` → "QML reloaded" or "restarted" with no errors.
- [ ] **Step 6: Commit** `git commit -m "Sidebar: one left grid, icons 14 px from the edge"`.

### Task 3: AlbumBanner component

**Files:**
- Create: `src/app/qml/sidebar/AlbumBanner.qml`
- Test: `tests/tst_sidebarrows.cpp`

**Interfaces:**
- Consumes: `Theme.navIconX`, `Theme.navIconSlot`, `Theme.navTextX` (Task 2).
- Produces: `AlbumBanner` with properties `label: string`, `coverSource: string`, `coverBlurred: bool`, `active: bool`, `dropTarget: bool`, `kind: string` (`""|"temporary"|"pinned"`), `closable: bool`, `closeLabel: string`, `toolTipText: string`; readonly `hovered: bool`, `scrim: var` (`[left, mid, right]` alphas currently in use), `showsCover: bool` (image ready and shown), `labelItem: Item`, `closeItem: Item`; signals `activated()`, `closeRequested()`, `middleClicked()`, `contextRequested(real x, real y)` with the same meaning as `NavRow`. Height 42.

- [ ] **Step 1: Write the failing tests:**

```cpp
void bannerScrimByState() {
    auto *b = make("import Panbooru\nAlbumBanner { width: 221; label: \"Sketches\" }");
    QCOMPARE(b->height(), 42.0);
    QCOMPARE(b->property("scrim").toList(), (QVariantList{0.90, 0.60, 0.25}));
    b->setProperty("active", true);
    QCOMPARE(b->property("scrim").toList(), (QVariantList{0.90, 0.40, 0.06}));
}
void coverFailedShowsFallback() {
    auto *b = make("import Panbooru\nAlbumBanner { width: 221; label: \"Inbox\"; coverSource: \"image://api/missing\" }");
    QTRY_VERIFY(!b->property("showsCover").toBool());   // fallback fill + icon, name still at 44
    QCOMPARE(xIn(b->property("labelItem").value<QQuickItem *>(), b), 44.0);
}
void blacklistedCoverBlurs() {
    auto *b = make("import Panbooru\nAlbumBanner { width: 221; label: \"A\"; coverSource: \"qrc:/x.png\"; coverBlurred: true }");
    QVERIFY(b->findChild<QObject *>("blurredCover"));      // BlurredCover loaded, objectName "blurredCover"
    QVERIFY(!b->findChild<QObject *>("sharpCover") || !b->findChild<QQuickItem *>("sharpCover")->isVisible());
}
void dropTargetBeatsActive() {
    auto *b = make("import Panbooru\nAlbumBanner { width: 221; label: \"A\"; active: true; dropTarget: true }");
    QCOMPARE(b->property("outlineColor").value<QColor>(), QColor("#90a9c5"));
}
void longNameElides() {
    auto *b = make("import Panbooru\nAlbumBanner { width: 221; closable: true; label: \"Portrait studies of the long winter and the spring after\" }");
    auto *label = b->property("labelItem").value<QQuickItem *>();
    auto *close = b->property("closeItem").value<QQuickItem *>();
    QVERIFY(label->property("truncated").toBool());
    QVERIFY(xIn(label, b) + label->width() <= xIn(close, b));
}
```
(`outlineColor` is a readonly property on the banner: drop `#90a9c5`, else active `#c4d0e4`, else transparent.) Hover is not unit-tested (no pointer offscreen); it reads `hovered` into the same scrim table.
- [ ] **Step 2: Run** `ctest --preset dev -R sidebarrows --output-on-failure` → FAIL (`AlbumBanner` is not a type).
- [ ] **Step 3: Implement `AlbumBanner.qml`.** Layers bottom to top: `#1b1e25` squircle fill; `SquircleImage` (objectName `sharpCover`, `PreserveAspectCrop`, `sourceSize.width: width * Screen.devicePixelRatio`, visible when not blurred) or a `Loader` with `BlurredCover` (objectName `blurredCover`) when `coverBlurred`; a horizontal `Gradient` of `#101115` at the `scrim` alphas (stops 0, 0.55, 1), shown only when `showsCover`; drop fill; outline `Rectangle` (radius 9, `outlineColor`); `Dashed`-style Canvas for `kind === "temporary"` (port the Canvas from `NavRow`, stroke `#8a93a3`, radius 9); album icon in the icon column when `!showsCover`; name `Text` at `Theme.navTextX`, elided to the close button; close button, `MouseArea`, `HoverHandler`, `FocusRing`, `ToolTip` and key handling as in `NavRow`.
- [ ] **Step 4: Run** `ctest --preset dev` → all PASS.
- [ ] **Step 5: Commit** `git commit -m "Sidebar: AlbumBanner row"`.

### Task 4: Album list uses banners

**Files:**
- Modify: `src/app/qml/sidebar/Sidebar.qml:364-435` (album `ListView`)
- Modify: `docs/features/mockups/kit/MockSidebar.qml` (album rows as banners)
- Modify: `docs/features/img/sidebar-albums-rows.png` only if the mockup changed

**Interfaces:**
- Consumes: `AlbumBanner` (Task 3), `Sidebar.coverSrc(album)`, `CollectionData.faceBlurred(Sidebar.coverFace(album))`.

- [ ] **Step 1: Swap the delegate:** `delegate: AlbumBanner { ... }` keeping every binding and handler of today's album `NavRow` (label, coverSource, coverBlurred, kind, active, dropTarget, closable, closeLabel, onActivated, onCloseRequested, onMiddleClicked, onContextRequested, the `DropArea`); remove `height: 36` and `iconName`; `ListView.spacing: 4`.
- [ ] **Step 2: Mockup kit:** `MockSidebar` album rows become `AlbumBanner`-shaped (placeholder `Art` under the same scrim), so feature mockups match the app. Render `docs/features/mockups/sidebar-albums/rows.qml` and one other kit mockup (`docs/features/mockups/tag-blacklist/*.qml`) to check the kit still loads: exit 0.
- [ ] **Step 3: Verify:** `cmake --build --preset dev && ctest --preset dev` → all PASS (incl. `mockup_render`); `tools/dev/reload` → no errors. Tell the owner what to look at: banners with covers, an empty album, an open unpinned album, dragging a post onto an album, the compact drawer.
- [ ] **Step 4: Commit** `git commit -m "Sidebar: album rows as cover banners"`.
