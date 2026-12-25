# Phone layout

> **Status (24 December 2026):** the Android build is back, optimised by default (`tools/dev/android`,
> [design](../superpowers/specs/2026-12-24-android-build-design.md)). "Platform gaps" below is
> still to be built.
>
> **Status (23 December 2026):** every screen now has its compact layout; the viewer, collections and
> settings sections below describe it as built. Fit and gestures are tested offscreen at 411 x 918
> and 360 wide with a simulated finger. How the gestures feel has not been tried on a phone.

Panbooru builds and runs on Android (the `android` preset, AGENTS.md), but it shows the desktop
layout: on a phone in portrait the sidebar takes about 60% of the screen and pages are cut off.
This design makes the same app comfortable on a phone without a second UI.

## What the owner asked for

- Step 3 of the Android port: a narrow layout, touch gestures, and Android's back gesture mapped
  to the app's history.
- Scope: "it should roughly have feature-parity with the desktop app. Unless a feature is
  literally not possible on mobile (like drag and drop out of a file manager [which maybe will
  work on samsung dex?])".
- Approach: one adaptive UI (approach A below), picked over a separate phone UI.

## Goals, non-goals, anti-goals

**Goals**

- Every desktop feature is reachable on a phone in portrait: searching (all filters, OR groups,
  autocomplete), the gallery and selection, the viewer, albums, favorites, saved searches, tasks,
  settings, workspaces, backup and downloads.
- Touch equivalents for everything that today needs hover, right-click, drag or a keyboard.
- Android's back gesture behaves like the mouse Back button already does.
- A wide window keeps the desktop layout, whatever the platform: Samsung DeX, tablets in
  landscape, ChromeOS.

**Non-goals**

- A third, tablet-specific layout. Medium widths get either the phone or the desktop layout.
- iOS, Play Store distribution, release signing.
- New features. Where the desktop lacks something, the phone lacks it too.

**Anti-goals** (failure even if it works)

- The desktop app changes look or behaviour. At desktop widths nothing may move.
- Phone and desktop drift apart: a feature that only works in one layout, or a phone screen that
  forks a desktop file instead of adapting it.
- Features hidden in the phone layout because they were awkward to fit.

## Approaches

**A. One adaptive UI (picked).** The existing QML switches to a compact layout below a width
breakpoint. Shared components learn touch. A component that truly cannot reflow may get a
compact variant, but it lives next to the desktop one and both are driven by the same state.
Every feature, present and future, reaches the phone; DeX and tablets get the desktop layout for
free; and the phone layout can be worked on by narrowing the desktop window. Cost: desktop files
change, so every change is checked at desktop width too.

**B. A separate phone UI** (`qml/phone/`) sharing controllers and models. Zero risk to desktop and
free rein for phone idioms such as bottom tabs, but every feature is built twice and parity
drifts. Rejected: it works against the parity goal.

## Design

### The compact switch

- `Shell.compact` (a property on the existing `Shell` singleton) is true when the window is
  narrower than **700 logical pixels**. It depends on width only, never on `Qt.platform.os`, so a
  DeX window gets the desktop layout and a narrow desktop window gets the phone layout.
- Components read `Shell.compact`; nothing else decides layout. Size constants that differ
  (touch targets, paddings, tile height) live in `Theme` as values chosen by `Shell.compact`.
- Touch-target minimum in compact: 48 logical pixels for anything tappable. Buttons, select boxes
  and single-line fields are drawn as 40 pixel pills inside it, icon buttons as circles.

### Window and system bars (Android)

- No Android title bar: the activity uses a theme without an action bar.
- Edge-to-edge: the app draws behind the status and navigation bars and pads its content with
  Qt's `SafeArea` margins (Qt 6.9+), so nothing sits under the status bar, the camera cutout or
  the gesture bar.
- Status bar icons are light (the app is dark).

### Shell: sidebar becomes a drawer

```
┌────────────────────┐        ┌──────────────┬─────┐
│ ☰  cat_ears    ⋮  │        │ Panbooru  ⇄  │     │
├────────────────────┤        │ + New search │     │
│ ▢ ▢ ▢              │  ☰ or  │ ◎ cat_ears   │ dim │
│ ▢ ▢ ▢              │ swipe  │ ◎ landscape  │     │
│ ▢ ▢ ▢              │ ─────► │ ALBUMS       │     │
│ ▢ ▢ ▢              │        │ ...          │     │
└────────────────────┘        │ Albums ...   │     │
                              └──────────────┴─────┘
```

- In compact, `AppShell` hosts the existing `Sidebar` in a `Drawer` from the left (85% of the
  width, at most 360) instead of the row. It opens from the sidebar toggle, by swiping in from the
  left edge or with the toggle's shortcut. The toggle is the desktop's, first in the navigation
  pill; in windows under 480 px, which have no pill, a button with the same icon (☰ in the
  sketches) stands at the left of each page's title, or of the search row on Explore, which has no
  title. The sidebar content is the same component.
- The drawer and every bottom sheet slide in and out as the desktop sidebar does (200 ms, OutCubic;
  at once under reduced motion).
- The dock's buttons have a larger icon with the label under it.
- Choosing anything in the drawer (a search, an album, a destination) navigates and closes it.
- `Shell.sidebarVisible` and the "toggle sidebar" shortcut keep working at desktop width; in
  compact the shortcut opens or closes the drawer.
- The drawer registers with `Layers`, so Back and Escape close it first.

### Back gesture and history

- Android Back (gesture or button) does what the mouse Back button does today: `Layers.closeTop()`
  (drawer, popover, dialog, sheet, viewer, inline edit), else `Shell.back()`. On Android popovers
  and dialogs count at every window width (`Shell.touch`), so also with the phone held sideways;
  in a wide desktop window the mouse Back button leaves them alone.
- With nothing to close and no history, Back leaves the app (Android's default: the activity goes
  to the background, the process keeps running).
- No Forward on phones: Android apps have Back only, and the owner asked whether one is needed
  ("on android apps, you rarely see a forward button"). A mouse Forward button keeps working
  (DeX); nothing is added for touch.

### Explore: search row and gallery

```
┌────────────────────┐
│ ☰ [🔖 cat_ears ⚙] │   one pill; its filter button opens the filters sheet
├────────────────────┤
│ rating, date, sort │   (filters sheet: rating, date, sort, media, gallery options)
└────────────────────┘
```

- The search row is the sidebar button (without a navigation pill) and the desktop's search pill, without
  pinned filters. Its filter button
  opens a **filters sheet** (bottom sheet) with the filters and Gallery options. The sheet edits the
  same draft state as the desktop's filter list; Search applies it in the same way, and the search
  button shows only while there is something to apply.
- Autocomplete shows above the on-screen keyboard; tapping a suggestion inserts it like Enter
  does. OR groups and highlighting are unchanged (they are keyboard-independent).
- The gallery keeps justified rows; a smaller target row height in compact gives about three
  tiles per row in portrait.
- **Tap** a tile opens the viewer (as a click does). **Long-press** a tile starts selection with
  that tile selected; while selecting, tap toggles tiles. This replaces Ctrl/Cmd/Shift-click.
  Range select: long-press a second tile while selecting selects everything between.
- The **selection bar** (which already replaces the search row while selecting) gains the actions
  the desktop reaches through right-click and drag: favorite, add to album (the album picker),
  quick-add target, download, remove, and a ⋮ menu for Select all, Deselect all and the rest of
  the tile menu (with "Slideshow from here").
- Hover-only tile affordances get touch forms: the blacklisted tile's "Show" is a tap on the eye;
  hover action buttons on a tile are not shown in compact (their actions are in the selection bar
  and the viewer).

### Dragging posts onto albums

Desktop drags posts onto sidebar albums and destinations. In compact the drawer is closed while
the gallery is visible, so drag is replaced by **Add to album** in the selection bar and in the
viewer. Drag stays enabled at desktop width (DeX, mouse).

### Viewer

- A tap shows the controls and the next tap hides them. They stay up until then, except over a playing
  video, where they hide by themselves. Tapping a video does this too; Play is in the video bar.
- Swipe left or right: next or previous post, which follows the finger. A short swipe springs back.
  Swipe down: close the viewer. Swiping works at the first zoom, and always on videos and
  blacklisted posts; a zoomed image pans instead.
- Pinch or double-tap zooms. A second finger during a swipe turns it into a pinch.
  After a pinch, the finger that stays down moves the picture or the post only as far as it goes.
- The icon bar holds album, favorite, download, details and ⋮. The ⋮ menu has Choose album (with a
  quick-add album set), Open booru page, Edit on booru, Copy booru link, Copy MD5 (developer mode),
  Notes (if the post has any), Slideshow, Fullscreen and Remove (in an album or Favorites).
- The [slideshow](slideshow.md)'s bar sits at the bottom, above the video bar. A tap shows and hides it
  with the other controls; while the slideshow plays they also hide by themselves.
- Details and tags open as a bottom sheet. Holding a tag opens its menu; choosing one closes the
  sheet. Widening the window swaps the sheet for the side panel.
- The video bar has no volume slider, only mute.

### Collections, saved searches, tasks

- Albums and Saved searches show two columns of cards, 12 px from the edges. The Albums tools are
  search, sort, Create album and a ⋮ menu with Import download.
- Holding a card or a sidebar row opens the menu that right-click opens on desktop. The card menu
  has "Select", which starts a selection; after that a tap adds or removes a card. Albums move with
  Move up and Move down in the menu, or by holding a sidebar row and dragging it.
- Dialogs taller than the window scroll their content and keep their buttons in sight. In the
  cover editor a tap places a picture; the four slots can still be dragged.
- Tasks (the sidebar task bar and list) live in the drawer as on desktop.
- In the workspace picker each row's buttons sit on a second line. Long toasts wrap.

### Settings

- The list of sections is the first screen; tapping one opens it full screen with a back arrow
  (and Back). The search field covers all sections; the back arrow and Back clear it first.
- Labels and hints sit above their controls. Text and number fields fill the width.
- Widening the window goes to the open section in the desktop page.
- Keyboard shortcuts stay (hardware keyboards and DeX), as the last section.

### Popovers, menus and dialogs

- `ContextMenu` opens at the long-press point; rows are 48 pixels high in compact.
- `Popover`s anchored to a button stay popovers if they fit; those wider than the window open as
  a bottom sheet (`Popover` decides, so callers do not change).
- `PbDialog` uses the full width minus margins in compact.
- Tooltips do not show on touch; anything a tooltip explains must also be in a label or menu text
  in compact.

### Platform gaps (Android, not layout)

Parity also needs these, which are not about width:

- **Downloads** save into the shared Pictures/Panbooru (MediaStore), so they show up in the
  gallery app. "Show in folder" is hidden on Android.
- **Backup export and restore** use the system file picker (Storage Access Framework content
  URLs). After a restore the app cannot relaunch itself with `QProcess`; it tells the user to
  reopen the app and closes.
- **Lifecycle**: when Android suspends the app, pending database writes finish and background
  tasks pause; they resume on return. Android may kill a backgrounded app, so anything the
  desktop keeps only in memory between quits must survive that.

## Testing

- Narrow the desktop window below 700 to work on and check the compact layout. The window's
  minimum width drops from 640 to 360 so real phone widths can be checked on desktop (the only
  visible desktop change: the window can be made narrower). The `mockups` tool renders compact
  screens to PNG for docs.
- Every change is checked at desktop width (nothing moves) and on the emulator.
- C++ logic added for this (MediaStore saving, lifecycle) gets Qt Tests where it can run on
  desktop.

## Left to the builder

- Exact breakpoint tuning around 700 if a page needs it, compact paddings and tile height.
- Which ⋮ overflow holds which viewer action.
- The order of work, as long as every step leaves desktop unchanged.

## Calls made without the owner (check these)

- Breakpoint by window width at 700 logical pixels, not by platform.
- Long-press starts selection (as in phone photo galleries); the tile menu's actions move to the
  selection bar and its ⋮.
- Back with nothing left leaves the app.
- The desktop window's minimum width drops to 360 so the compact layout can be checked on desktop.
- Filters move into a bottom sheet in compact.
- Drag onto albums becomes Add to album in compact; drag stays at desktop width.
- Downloads go to Pictures/Panbooru.
