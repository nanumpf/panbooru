# Drag out, drop links, hover shortcuts, Quick Look

Four small things that make the gallery feel native: keys act on the tile under the pointer,
Space peeks at a post without leaving the gallery, tiles drag out as files, and Gelbooru links
dropped or pasted onto the window open in Panbooru.

## What the owner asked for

- Drag a tile into Finder or Discord to drop the original; drop a Gelbooru post link onto the
  window (or paste it) to open it: "yeah".
- On Quick Look: "space while hovering over the thumbnail? Or when one image is selected?
  Generally, it would be nice if shortcuts like add to album, to favorites, and quick look would
  work when hovering and then pressing the key."

## Design

### Keys act on the hovered tile

![Right after a key: W favorites the hovered post with a heart pulse; S toggles it in the target album with a pill naming the album; on a selected tile the key acts on the whole selection](img/drag-and-hover-actions-hover-keys.png)

**Which post a key acts on**, first match wins:

1. A text field has focus: nothing (existing rule; Escape still works).
2. The viewer is open: the displayed post (unchanged).
3. Quick Look is open: the peeked post.
4. **The pointer is over a tile** and has moved since the gallery last scrolled: that tile. If
   that tile is selected, the whole selection (same rule as dragging a selected tile).
5. A tile has keyboard focus (Tab): that tile.
6. Multi-select mode with a selection: the selection, for keys that have a bulk meaning.
7. Otherwise nothing, silently.

Rule 4's "moved since the last scroll" matters: after scrolling with the wheel or keys, the tile
that slid under a still pointer was not chosen, so it is not a target until the pointer moves.

**Keys** (all existing ids, now also live in galleries; all customizable):

| Key | Gallery action | Note |
|---|---|---|
| W | Toggle favorite | Bulk: the selection bar's rule (favorite all unless all are favorites). |
| S | Toggle in the target album if one is armed, else open the album picker on the tile's book-image button | Same as the viewer and the tile button. |
| Shift+S | Open the album picker | Always the picker. |
| Space | Quick Look (new `quick-look` id) | Replaces "Space opens the focused tile"; Enter still opens the viewer. |
| Mod+Backspace | Remove, collections only | **Not** hover-driven: removal stays on the selection or the viewer, so a stray key never removes the post under the pointer. |
| Mod+Z | Undo the last quick add / removal | Unchanged. |

No new letters are taken: W and S already mean favorite and album in the viewer, and A/D/F/I/J/L
keep their viewer meanings (they do nothing in the gallery).

**Feedback stays on the tile.** The spec says successful favorite and album changes show only the
new state, no toast; the eyes are on the tile anyway:

- W: the tile's actions appear (as on hover), the heart fills with one 180 ms scale pulse and a
  fading ring, the red favorite outline appears. Unfavorite: the heart empties, no pulse.
- S with a target: the album button turns green (existing in-target look) and a small glass pill
  at the bottom center of the tile names the album for 1.2 s ("Wallpapers"; "Removed from
  Wallpapers" on toggle-off). The usual add/remove sound plays.
- On a selected tile the pill gives the count ("3 favorited", "Added 3 to Wallpapers"), because
  most of the change is off-screen.
- Failures keep the spec's small error with Retry.

### Quick Look

![Quick Look: Space on a hovered tile opens a peek over a dimmed window, with neighbor arrows and a small glass bar](img/drag-and-hover-actions-quick-look.png)

A peek, not the viewer: no backdrop blur, no tag panel, no zoom, no URL or history change.

- **Open:** Space with a target from the precedence list (hovered tile, else focused tile, else a
  single selected post). With several selected, Space peeks the hovered one, or the first.
- **Look:** a scrim over the whole window, the image centered at most 80 % of the content area
  with the tile's corner radius, morphing out of the tile (the viewer's open morph, shorter).
  Under it one glass bar: album and heart buttons, size and position ("2480 × 3508 · 12 of 240"),
  then key hints Enter Open and Space Close. Round glass buttons at the sides when there is a
  neighbor.
- **Keys:** Left/Right (and A/D) move to the previous/next post in gallery order, the gallery
  scrolling underneath so the tile is visible when the peek closes; W, S, Shift+S act on the
  peeked post; Enter opens the viewer at it; Space or Escape closes, morphing back into the tile.
- **Mouse:** click the scrim to close, click the image to open the viewer, the side buttons step.
- **Media:** shows the thumb at once, then the `display` sample when it arrives (spinner only if
  that takes over 300 ms). Videos play muted and looped from the start; animated images play.
- Quick Look follows the topmost-layer Escape rule and is not available while text is focused.

### Drag out to other apps

![Dragging three selected posts past the window edge: a fanned stack with a count badge, the source tiles dimmed](img/drag-and-hover-actions-drag-out.png)

- The existing tile drag gains files. One drag carries both the internal post payload (sidebar
  drops keep working) and a list of files for other apps.
- **Ghost:** the grabbed tile, at most 220 px. With several posts, up to three tiles fanned
  (−8°, 0°, +6°) and a blue count badge. The source tiles dim while the drag is live.
- **Which file:** the original when Panbooru has it locally (saved library media, or a remote
  original already cached by the viewer). Otherwise the best local image, the 1920 px `display`
  sample, named with a `_sample` suffix so nobody mistakes it for the original. On macOS, phase 2
  replaces this fallback with a file promise so Finder receives the real original once it
  downloads.
- **File names:** `gelbooru_<id>.<ext>`, copied (or hard-linked) into a per-drag folder in the
  cache, so other apps never see library paths or upstream URLs and cannot move library files.
  The folder is cleared on the next launch.
- Dropping onto Panbooru's own window does nothing new: the content-area link drop ignores drags
  that carry the internal payload.

### Drop or paste a link

![A Gelbooru post link dragged in from a browser: the content area shows one dashed drop zone, "Open post 9876543 / In a new view below kantoku"](img/drag-and-hover-actions-drop-in.png)

- **What is accepted:** Gelbooru URLs only, from `text/uri-list` or plain text. A post link
  (`page=post&s=view&id=N`) opens that post; a list link (`page=post&s=list&tags=…`) opens a
  search. Several post links open one view with those posts. Anything else is refused at drag
  enter, so no overlay appears and the cursor shows "not allowed".
- **Overlay:** only over the content area: a dark scrim, a dashed 1.5 px `Theme.blue` rounded
  zone, the external icon and one line saying exactly what will happen: "Open post 9876543",
  "Search kantoku", "Open 3 posts", with a muted second line "In a new view below *view*".
- **Result:** a new exploration view, child of the active view (see `view-lineage`), activated.
  A single post opens straight into the viewer on that post; a search opens in the gallery.
- **Paste:** Mod+V outside text fields does the same with a clipboard link, without an overlay.
  A clipboard without a Gelbooru link does nothing (no error toast).
- The link is never fetched as given. Panbooru parses the post id or tags and asks its own
  Gelbooru client, through `SafeFetcher`, with the configured credentials.

## Behavior and rules

- Hover targeting is per gallery: the gallery tracks `hoveredIndex` and `pointerMovedSinceScroll`;
  the tile under a stationary pointer after a scroll is not a target.
- Keys on the hovered tile do not move keyboard focus or the selection anchor.
- In multi-select mode with no hovered or focused tile, W and S act on the selection; Space peeks
  the first selected post.
- Drag-out of a whole-query selection carries only loaded posts, capped at 100 files; the badge
  shows the real count, and a toast explains the cap when it applies.
- Dropping more than 20 post links opens the first 20 and says so in a toast.

## Architecture fit

- **Shortcuts:** `quick-look` (Space) added to the definitions in `shortcutscontroller.cpp`;
  Space keeps meaning play/pause in the viewer (different scope). The gallery's `Keys.onPressed`
  in `explore/Gallery.qml` matches `favorite`, `album`, `quick-look`, resolves the target with a
  small pure function (`core/hovertarget`: inputs are hovered, focused, selection, scroll state;
  unit-tested), and calls the existing `toggleFavorite`/`tileAlbum`/`QuickAlbum.toggle` paths.
  `GalleryTile.qml` gains a `flash(kind, text)` for the pulse and pill and loses its Space handler.
- **Quick Look:** new `explore/QuickLook.qml` in the shell's layer stack (`Layers.push`), reusing
  the viewer's media path (`MediaLogic`, `Api.image` display recipe) and morph math. No new
  backend service.
- **Drag-out files:** a backend call `media.exportForDrag(postRefs) -> [localFileUrl]` runs on
  the media worker (never the GUI thread): it resolves originals or cached display samples
  through `DerivativeService`/`RemoteMedia`, copies or links them into
  `<Cache>/Panbooru/drag/<uuid>/`, and returns file URLs. To keep drag start instant, the gallery
  asks for the hovered or selected posts' export on press (before the drag threshold); most are
  local copies. `Drag.mimeData` gets `text/uri-list` plus the internal
  `application/x-panbooru-posts`. **The current `text/plain` JSON payload is removed**: dropped
  into Discord or a text field it would paste raw JSON; the sidebar reads the internal type only.
  Phase 2 (macOS): an Objective-C++ shim using `NSFilePromiseProvider` that downloads originals
  through the backend when the drop lands.
- **Drop-in and paste:** a `DropArea` in the explore page and a Mod+V handler in `AppShell.qml`
  pass the text to a pure parser (`core/gelboorulink`: post ids, tags, refuses other hosts; tested
  with vectors of real-world URL shapes) and then to the workspace controller to create the child
  view. No network access outside `SafeFetcher`; QML never handles the URL beyond handing the
  dropped text to the parser.
- Files: `shortcutscontroller.cpp`, `explore/Gallery.qml`, `explore/GalleryTile.qml`, new
  `explore/QuickLook.qml`, `pages/ExplorePage.qml`, `AppShell.qml`, `sidebar/Sidebar.qml` (drop
  reads the internal type only), `src/backend/media/` (export), new `src/core/hovertarget.*` and
  `src/core/gelboorulink.*`, tests.

## Alternatives considered

- **Hover beats everything, including the selection.** Simple, but pressing W with three posts
  selected while the pointer rests on an unrelated tile would favorite the wrong post. Selected
  tile means selection; unselected hovered tile means that tile.
- **Space only for a single selected post** (Finder-like). Requires a click first, which in
  Panbooru opens the viewer; hover is the natural target here.
- **Success toasts for hover actions.** Against the spec's no-success-toast rule and noisy when
  favoriting quickly.
- **Drag-out fetches the original before the drag starts.** Blocks the gesture for seconds on a
  slow connection; the sample fallback plus file promises is better.
- **Open dropped links in the current view.** Destroys the current context; a child view keeps it
  and records where the link went.

## Risks and open questions

1. Discord and other Electron apps do not accept macOS file promises; they will keep receiving
   the sample for remote posts not yet downloaded. Acceptable, or download originals for drags
   when the post is under some size?
2. Hard links into the cache share the inode with library files; an app that edits the dropped
   file in place would edit the library copy. Proposed: copy, not link (cheap at these sizes).
3. Space is today's "open focused tile" for keyboard users; moving it to Quick Look changes a
   habit. Enter remains, and the change is listed in Settings.
4. Multi-link drops: Gelbooru's OR syntax for ids needs checking; otherwise open several views.

## Phases and effort

1. **Hover shortcuts** (S): target resolver, W/S/Shift+S in galleries, tile pulse and pill.
2. **Quick Look** (M).
3. **Drag-out with local files** (M): export call, uri-list, ghost stack, remove `text/plain`.
4. **Drop and paste links** (S): parser, overlay, child view.
5. **macOS file promises for originals** (M).
