# Command palette (Cmd+K)

One keyboard-first box to **jump** to anything that is already open or saved (exploration views,
recently closed views, albums, Favorites, saved searches, settings sections) and to **run** the
app's actions with their shortcuts shown. It does not search tags; tag search stays in the search
field. Typing a tag gives at most one fallback row, *New search for …*.

## What the owner asked for

> "What exactly do you mean with search over tags? That is already done in the searches
> themselves. But open searches/album searches would be a nice feature. What actions would there
> even be? Let's flesh that out. This idea has potential with some planning."

So the palette:

- **drops tag search**, keeping a single *New search for <tag>* fallback row;
- focuses on **jumping between open searches** (there can be 50 views) and on **album searches**,
  meaning searching *within* an album straight from the palette;
- gets a **concrete action list**, and a reason for each entry is below.

## Design

### Empty state: recents

![Cmd+K with nothing typed](img/command-palette-empty.png)

- Opens centered over the content, 110 px from the top, 640 px wide, on `PopupSurface`
  (`Theme.popupBg`, `popupBorder`, `radiusPopup`). A light scrim (`Theme.scrim` at 55 %) dims the
  window. The palette is modal for the keyboard only: clicking outside closes it.
- Query line: `search` icon, 15 px text, placeholder *Go to a view, album or action…*. A hairline
  separates it from the results.
- **Recent** (up to 5): the destinations and actions used most recently and most often (ranking
  below). Mixed kinds are allowed; each row says what it is in faint detail text (*View*, *Album ·
  1,204*, *Saved search*).
- **Actions** (up to 3): actions for where you are. In an exploration gallery that is New search,
  Reopen closed view (its detail names the view that would come back), and Close view.
- The first row is selected. Enter opens it immediately, so **Cmd+K, Enter** returns to the
  previous place, like a quick switcher.
- A footer lists the keys in faint key caps (`KeyCaps`): Open, In new view, Close. It changes per
  mode. This is the only place that teaches Cmd+Enter and Tab, which is why it stays.

### Typing: mixed results

![Typing "miku"](img/command-palette-query.png)

- Results are grouped: **Views** (open first, then recently closed, marked *Closed 2 h ago ·
  reopen*), **Albums** (with Favorites), **Saved searches**, **Settings** (sections and
  individual settings, using the Settings page's own search index), and **Actions**.
- Groups are ordered by their best match. Each group shows up to 4 rows; if more match, a last
  row reads *7 more albums*, and Enter on it expands the group in place.
- Matched characters are drawn brighter and medium weight. Labels stay `Theme.text`. The icon
  carries the color: a view's icon and color follow its first tag (as in the sidebar), and albums
  show their cover tile.
- The **fallback row** always comes last, after a hairline: *New search for hatsune_miku*. When
  the typed text is not an exact tag, it uses the top autocomplete result, colored by category,
  with detail *Top tag for miku*. Enter opens a new view and runs it (the same as New search plus
  submit). Cmd+Enter opens it in the background below the current view, like a Cmd-click on a tag.
  If nothing else matches, the fallback is the first row and is selected.

### Album search (scope)

![Tab scopes the palette to an album](img/command-palette-scope.png)

- **Tab** on an album or Favorites row scopes the palette to that collection. Its name stays in
  front of the query as muted text followed by a faint `›`. This is plain text, not a pill.
- Typed tags are colored (as in the search field) and complete **only from that collection's
  tags** (the existing album-scoped suggest). Rows: *Search Wallpapers for scenery sky* with its
  local match count (a SQL count on DbThread), then *Tags in this album*.
- Enter opens the album with that search applied. Cmd+Enter creates a collection-scoped view
  in the view list (the Shift-click rule in UI Decisions §16), with its title *Wallpapers scenery
  sky*.
- Backspace on an empty query leaves the scope. Esc closes the palette.

### Actions mode (`>`)

![">" lists every action available here](img/command-palette-actions.png)

**Decision: no prefix is required.** Actions match in the mixed results like everything else. A
leading `>` **narrows** the list to actions only, and with nothing after it lists every action
available here, grouped. That serves browsing ("what can I do?") without making people learn a
mode. Backspace over the `>` returns to all results. No other prefixes (`#`, `@`, `/`): one is
easy to remember, and more would be clutter.

### In the viewer

![Cmd+K over the viewer](img/command-palette-viewer.png)

- **This post** comes first: Favorite (W), Add to album… (S), Add to the target album when one is
  armed, Download original, Copy Gelbooru link.
- **Search from this post**: the post's artist, character and copyright tags (at most 4,
  category-colored, with counts). Enter runs a search in the current view, like a double-click
  on the tag. Cmd+Enter opens a background view, like a Cmd-click. This is the only place the
  palette lists tags, and they are the post's own, not a search.
- **Viewer**: Fullscreen (F), Details (I).
- The surface stays opaque over the viewer. Glass is for chrome over the image, and a list of
  text needs the solid surface.

### Keyboard and mouse

| Input | Result |
|---|---|
| Cmd+K (Ctrl+K) | Open; again closes. Works in gallery, viewer, albums, settings, and while the search field has focus |
| Up / Down, Ctrl+P / Ctrl+N | Move the selection (wraps) |
| Enter | Open / run the selected row; the palette closes |
| Cmd+Enter | Open as a new view (saved search, album, tag fallback, closed view) |
| Tab | On an album or Favorites row: scope to it. Elsewhere: nothing |
| Backspace on empty query | Leave scope, or leave `>` mode |
| Esc | Close (topmost-layer rule via `Layers`) |
| Hover / click | Hover moves the selection; click runs |
| Click outside | Close |

A run action that needs a dialog (*Export album…*, *Switch workspace…*, *Rename view*) closes the
palette and opens that dialog. *Switch workspace…* is an exception: it becomes a scope
(*Workspaces ›*) listing workspaces by last use. Taking over a workspace held elsewhere still goes
through the existing confirmation.

## The action list

Every action is either already reachable by a shortcut or menu (so the palette makes it
discoverable and shows the key), or buried in a context menu or settings page today. Actions that
do not apply where you are are **hidden, not disabled**.

| Group | Action | Shortcut | Shown when | Why it belongs |
|---|---|---|---|---|
| Views | New search | Cmd+T | always | Core |
| | Reopen closed view (detail: its name) | Shift+T | closed history not empty | The name tells you *what* returns |
| | Close view | Shift+W | a closable context is active | Core |
| | Close other views | | more than 1 view | With 50 views, today this takes 49 middle-clicks |
| | Duplicate view | | exploration view | Branch a search without retyping it |
| | Rename view | | exploration view | Inline rename is hard to find (double-click) |
| | Save search / Remove saved search | | exploration view | Mirrors the bookmark button |
| | Back / Forward | Cmd+[ / Cmd+] | history exists | Menu parity |
| | Hide / Show sidebar | Cmd+\ | always | Menu parity |
| Go | Explore, Albums, Favorites, Saved searches, Settings | Cmd+1…4, Cmd+, | always (as destinations) | Menu parity |
| This post | Favorite / Unfavorite | W | viewer, or one selected tile | Core |
| | Add to album… | S | same | Core |
| | Add to *<target album>* | | target armed | One step instead of two |
| | Remove from album / Favorites | Cmd+Backspace | in a collection | Core |
| | Download original | | same | Context menu only today |
| | Copy Gelbooru link | | same | Context menu only today |
| | Fullscreen, Details | F, I | viewer | Discoverability |
| Selection | Select all / Deselect all | Cmd+A / Cmd+Shift+A | gallery | Menu parity |
| | Add selection to album…, Download selection | | selection exists | Selection bar parity |
| This album | Shuffle album (Random sort, fresh seed) | | album | Common, takes 3 clicks today |
| | Export album… | | album | Buried in context menu |
| | Pin / Unpin, Rename album, Edit cover… | | album | Context-menu parity |
| Library | Retry failed downloads (detail: count) | | failed jobs > 0 | Otherwise found only in the task list |
| | Back up now (detail: last backup) | | always | Otherwise in Settings › Backup |
| | Switch workspace… | | always | Workspace picker today needs log-out |
| | Switch to / leave safe workspace | | a safe workspace exists | Quick privacy switch |
| Settings | Each section, and each individual setting (via the page's search index) | | always (as destinations) | "Where was that toggle?" |

Not included: slideshow (no such feature yet; it slots in under Viewer once it exists), raw tag
search, and anything destructive without its own confirmation. *Delete album* is left out of the
palette entirely: Enter is too quick for that.

## Behavior and rules

**Ranking.** `score = match × (1 + 0.6·frecency) + context`.

- `match`: 1.0 exact label, 0.9 label prefix, 0.8 word-start match (`hm` → **h**atsune_**m**iku,
  where `_` and space count as word breaks), 0.6 substring, 0.3 subsequence with a gap penalty.
  Anything below 0.25 is dropped. Aliases add match text without showing: *Hide sidebar* also
  matches "panel", *Back up now* matches "backup".
- `frecency` (0–1): use count with exponential decay (half-life 7 days), normalized to the
  highest. Stored per item key (`view:<id>`, `album:<id>`, `action:<id>`, `setting:<id>`) in
  QSettings (`palette-usage`, at most 300 keys, the oldest pruned). Opening something from the
  sidebar counts too, so recents reflect real use, not only palette use.
- `context`: +0.3 for "This post"/"This album" actions in their context. The active view is
  ranked last among views (you are already there), and never shown in Recent.
- Ties break by kind order: views, albums, saved searches, actions, settings.

**Context** is captured when the palette opens: page, active view or album, whether the viewer is
open and which post, selection count, target album, safe workspace. Results do not reshuffle
while it is open, except as the query filters them.

**Minimal by construction.** One input, one list, one footer line; no icons in the header beyond
search; no previews or thumbnails beyond album covers; no nested menus except the two scopes
(album, workspaces).

## How it fits the architecture

- **`src/core/fuzzymatch.{h,cpp}`** (new, QtCore only): scoring and matched-range output.
  Unit-tested; there is no TypeScript original, so no vectors.
- **`src/app/paletteactions.{h,cpp}`** (new): an action registry `{id, label, aliases, icon,
  group, shortcutId?, when(context)}`. Action ids reuse the shortcut ids in
  `shortcutscontroller.cpp` (`new-search`, `reopen`, `close`, `favorite`, `album`, `fullscreen`,
  `details`, `select-all`, `deselect`, `remove`, …), so key caps come from
  `Shortcuts.sequence(id)` and always follow the user's rebinding. Running an action emits
  `triggered(id)`. QML (`Shell`, the viewer and page handlers that already exist for shortcuts
  and menus) performs it, so there is no second implementation of any action.
- **`src/app/palettemodel.{h,cpp}`** (new, `QAbstractListModel`): it merges sources, scores them on
  the GUI thread (a few hundred items, well under 1 ms) and holds frecency. Sources:
  - views and closed history from `Shell`/workspace state (already in memory);
  - albums and saved searches from `AlbumsController` and `SavedSearchesController` (their loaded
    lists, no new SQL);
  - settings entries from a shared section and keyword list moved out of `SettingsPage.qml` so
    both use it;
  - in album scope: `CollectionController`'s scoped suggest and a local count (DbThread, async);
  - the tag fallback: the existing debounced `SourceController.suggest` (only the top result,
    started after 250 ms, only when the query looks like one tag). Upstream URLs never reach QML.
- **`src/app/qml/shell/CommandPalette.qml`** (new): a `Popup` registered with `Layers`, using
  `PopupSurface`, `KeyCaps`, `Icon` and the `SquircleMask` album cover.
- **Shortcut:** a new id `palette` with default **Mod+K** in `shortcutscontroller.cpp`
  (definition: *Command palette*). Cmd+K is free: the menus use T, Shift+T, W, Shift+W, [, ], \,
  1–4 and comma; the Settings page uses Cmd+F, and app keys are T, Shift+T, Shift+W, A, D, F, I,
  W, S, Space, J, L. Add **Go › Command Palette… ⌘K** to `Main.qml` so it is discoverable from the
  menu bar. Because the chord has a modifier, it is allowed while a text field has focus (unlike
  bare-key shortcuts).
- **Actions that are new behavior** (Close other views, Duplicate view, Shuffle album, Copy
  Gelbooru link, Download original) need small `Shell`/controller functions. The link is built by
  the backend from the post id, and `SourceController` gives QML a page URL only for the clipboard.
  Whether that counts as an "upstream URL" under the invariant is an open question.
- **Schema:** none.

## Alternatives considered

- **Mandatory modes** (`>` actions, `#` tags, `@` albums), as in VS Code. This is powerful, but
  the owner wants it minimal, and mixed results with an optional `>` cover the same ground.
- **Separate quick switcher (Cmd+P) and command list (Cmd+Shift+P).** Two things to learn for a
  small app; rejected.
- **A tag-search palette.** The owner rejected it: tags already have the search field.
- **Glass surface in the viewer.** Text lists are hard to read over images; the opaque popup is
  consistent with popovers everywhere else.
- **Showing disabled actions.** They add noise. Hidden actions still appear under `>` when their
  context exists.

## Risks and open questions for the owner

1. **Cmd+Enter = "as a new view"** for saved searches and albums: is that the right mapping, or
   should it be Shift+Enter, to echo Shift-click on sidebar items?
2. **Recently closed views in results**: how far back? Proposed: the current Shift+T history (in
   the workspace), capped at 20.
3. **Copy Gelbooru link** exposes a page URL to the clipboard via QML. Is that acceptable under
   "QML never sees upstream URLs" (it is not a media or API URL), or should the backend write to
   the clipboard itself?
4. **Frecency across workspaces**: shared (simpler) or per workspace? Views are per workspace, so
   proposed: per workspace for views and albums, shared for actions and settings.
5. Should the scrim exist at all? A palette without a scrim feels lighter, but loses focus over
   busy thumbnails.

## Phases

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Switcher | Fuzzy matcher, model with views, albums, Favorites, saved searches and settings; recents and frecency; Cmd+K, menu item, popup | M | Q2, Q4, Q5; heavy feel | None |
| 2. Actions | Registry with shortcut ids and context predicates; `>` mode; the existing actions wired; the new small actions (Close other views, Duplicate view, Shuffle, Retry failed, Back up now) | M | Q1; light feel | None |
| 3. Scopes | Album/Favorites scope with scoped completion and local count; workspaces scope; tag fallback row | S | Light feel | None |
| 4. Viewer context | This post, Search from this post | XS | Q3 | `invariant` (a Gelbooru URL through QML) |
