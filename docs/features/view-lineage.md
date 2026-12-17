# View lineage

Record which exploration view was opened from which, show it with almost no ink, and use it for
the things a long view list needs: closing a whole branch, closing views nobody went back to, and
finding a view among fifty.

At rest the list only gains a small indent: children sit 16 px in, directly under their parent.
The tree's lines appear only while the pointer is over a member of a family. No headings, no
chevrons, no counts.

## What the owner asked for

The idea came from the owner's brother: opening an artist from view A creates view B, so keep the
link and offer "close this branch", "close stale views" and search over open views. The owner:

> "I thought it would add too much clutter. My main goal is to keep Panbooru minimal aesthetically
> while providing the best features a booru browser could have. But if you find a UI/UX that can
> represent these trees but is minimal, let's go for it."

So minimalism is the hard requirement. The tree has to earn every pixel it uses.

## Design

### Candidates

![Four minimal ways to show lineage: (A) indent with lines on hover, (B) a quiet permanent guide, (C) collapsible families, (D) a breadcrumb in the tooltip](img/view-lineage-candidates.png)

| | At rest | Reads as a tree | Cost |
|---|---|---|---|
| **A. Indent, lines on hover** | 16 px indent only | Yes: indent at a glance, lines on demand | Nothing new at rest |
| B. Quiet guide | Indent plus a 1 px guide | Yes, always | A permanent line on every family; busier with many families |
| C. Collapsible families | Indent, chevron and count on each root | Yes, and big trees can fold | Two new controls per root; folded views hide state (selection badges, progress) |
| D. Breadcrumb on hover | Nothing changes | No: you learn one link at a time | Lineage is invisible, so "Close branch" acts on something you cannot see |

**Recommendation: A.** The indent alone already tells you "these came from that", and costs
nothing when there are no children. The lines answer the rarer "which of these is whose
grandchild" question exactly when you are pointing at it. D is the most minimal but makes the
branch actions blind; C fights the owner's goal; B is A with the lines left on.

D's breadcrumb is still worth keeping as a detail of A: the tooltip that already shows a
truncated view's full title gains a muted "From kantoku › hatsune miku" line for children,
shown after the usual tooltip delay. It costs nothing at rest.

### The recommendation in the window

![Recommended design: hovering hatsune miku draws hairlines for the kantoku family; its context menu holds Close branch, Close others and Close stale views](img/view-lineage-recommended.png)

- **Indent.** 16 px per level, applied to the whole row (background, icon, label). Depth is drawn
  up to 2; deeper views keep their real parent but draw at 2, so labels never get squeezed.
- **Hairlines on hover.** Hovering or keyboard-focusing any row of a family draws 1 px lines
  (`#4a5160`) in the icon column: a stem below each parent's icon, a short rounded elbow into each
  child's icon. The rest of the family gets a barely visible wash (`#13151a`) so the group reads as
  one. Lines fade in over `Theme.hoverMs` and out on leave; reduced motion shows them at once.
- **No lines on a lone root.** Hovering a view with no family draws nothing extra.
- **Active highlight and close button** are unchanged and stay on the indented row.
- **Viewer session marks** (UI Decisions 16, views created in this viewer session) keep their own
  treatment and simply appear indented under the view they came from.

### Context menu

The view menu keeps Save search and Duplicate in new view, then a group of close actions:

| Item | Shown when | Does |
|---|---|---|
| Close view | always | Unchanged (Shift+W). Children are promoted, see below. |
| Close branch | the view has children; detail shows the count ("2 views") | Closes the view and all its descendants. |
| Close others | more than one view | Closes every exploration view except this one and its ancestors. |
| Close stale views ▸ | some view qualifies | Submenu: Not opened today / Not opened in 3 days / Not opened in a week, each with its count; rows with 0 are disabled. |

Close stale views is on every view's menu because it is about the list, not the row. It never
closes the active view, a view with a selection, a view with an armed target album, or a view whose
query-wide task is running.

### Closing a parent, and undo

![Closing a parent promotes its children in place; Close branch removes the family; bulk closes get one toast with Undo](img/view-lineage-reparent.png)

- **Close view on a parent:** its children move up one level (to the closed view's parent, or to
  root) and keep their place. Nothing else moves. If the closed view was active, the existing
  return-history rule picks the next destination.
- **Bulk closes** (branch, others, stale) are one action: one toast "Closed 4 views" with
  **Undo** (info tone, 5 s, like other toasts with an action), and one entry in closed history so
  a single Shift+T restores all of them, positions and lineage included. Single Close view keeps
  today's behavior and shows no toast.

### Finding a view among many

> **Reconciled with [command-palette.md](command-palette.md):** both designs claimed Cmd+K. If the
> palette ships, "Go to view" is not a separate popover. It becomes the palette's Views section,
> and the "from *parent*" lineage hint and the last-opened time below move into those rows. The
> popover described here is the fallback only if the palette is not built.

![Mod+K opens Go to view: matches show the parent in muted text and when the view was last opened](img/view-lineage-jump.png)

A sidebar filter field would be permanent chrome for a rare need. Instead **Mod+K** (new
customizable `go-to-view` shortcut, also in the sidebar's view menu as "Go to view…") opens a
small popover centered at the top of the content area:

- One field, focused, with an Esc cap. Matches title, applied query and custom name, fuzzy,
  ranked by match then by last opened.
- Each result: the view's icon and title in its category color, a muted "from *parent*" for
  children (tells two "hatsune miku" views apart), and the last-opened time at the right.
- Up/Down move, Enter activates, Escape closes and returns focus. Empty field lists views by last
  opened, which doubles as a "recent views" switcher.

### Ordering with 50 views

The spec rules stay; lineage only adds family coherence:

- **New search, T, saved searches, Shift-click collection copies** create roots at the top
  (unchanged).
- **Tag middle/Cmd-click, Duplicate in new view, a dropped or pasted link** create a child of the
  view they were made from, inserted directly below it, above older siblings (the spec already
  says "directly below the current view"; newest-first among siblings follows from that). From a
  pinned album or Favorites there is no parent view, so the new view is a root at the top, as now.
- **Dragging a parent moves its whole family.** Dragging a child among its siblings reorders it.
  Dropping a child anywhere outside its family's range detaches it (it becomes a root); the drop
  indicator shows the indent it will get. There is no way to attach a view to a new parent by drag
  in v1.
- **No automatic reordering.** Activating a view never moves it; recency lives in Go to view and
  in stale closing, not in the list order.

## Behavior and rules

- A view's lineage is `parentId` only. Depth, families and counts are derived.
- When a parent is closed by any path (Close view, middle-click, Shift+W, album deletion closing
  album-scoped copies), its children are re-parented to its parent.
- Shift+T of a single view restores its `parentId` only if that parent is still open; otherwise it
  comes back as a root at its old index.
- `lastActiveAt` updates when a view becomes active (including through Go to view) and is restored
  with the workspace. Views from a workspace that predates this feature get the workspace's load
  time, so nothing looks stale on first run.
- Stale counts are computed when the menu opens; the action re-checks before closing.
- Keyboard: the hover lines also show for the focused row, so lineage is visible without a mouse.
  Accessible name of a child row: "hatsune miku, opened from kantoku".

## Architecture fit

- **Model:** `ExplorationView` gains native-only fields `parentId` (optional) and `lastActiveAt`
  (ms), like the existing native `lastViewedId`. They are not in the ported `navigation.ts`, so no
  vector changes; new behavior gets new Qt tests (`tst_viewlineage`).
- **Pure logic in `src/core/viewlineage.{h,cpp}`** (QtCore only): `insertChild`, `promoteChildren`,
  `familyRange`, `branchIds`, `staleIds(views, now, threshold, exclusions)`, `moveFamily`. The
  workspace controller calls these; QML gets flat rows with `depth`, `hasChildren`, `isLast`,
  `passLevels` for drawing.
- **Persistence:** `checkpointViewToJson` writes `parentId` and `lastActiveAt`; `sanitizeCheckpoint`
  drops a `parentId` that does not name an open view and breaks cycles. `ClosedCheckpoint` gains a
  group form (a list of views with indices) so one Shift+T restores a bulk close; the 30-entry
  `kClosedLimit` counts groups. Checkpoints are written through `WorkspaceService` on `DbThread` as
  today; nothing new touches SQL.
- **GUI:** `sidebar/Sidebar.qml` view delegate gets `x: depth * 16`, a small `LineageLines` item
  (one Canvas per row, painted only while its family is hovered), the new menu items and the
  breadcrumb tooltip line. New `sidebar/GoToView.qml` (Popover). `shortcutscontroller.cpp` gains
  `go-to-view` (Mod+K). Nothing blocks the GUI thread: all of this is in-memory workspace state.
- Files: `src/core/navigation.h`, `src/core/workspace.{h,cpp}`, new `src/core/viewlineage.*`, the
  workspace controller in `src/app`, `sidebar/Sidebar.qml`, new `sidebar/GoToView.qml`,
  `shortcutscontroller.cpp`, `tests/tst_viewlineage.cpp`.

## Alternatives considered

- **B (permanent guide)** and **C (collapsible families)**: see the table above.
- **D alone**: rejected because branch actions would act on an invisible structure.
- **Separate "tree view" mode for the sidebar**: two modes is more clutter, not less.
- **Grouping by color or a family tint**: conflicts with category colors, which already color the
  icon and title.
- **Auto-close stale views on launch**: surprising and lossy; an explicit menu action with counts
  and Undo is enough.

## Risks and open questions

1. Should Go to view also list temporary albums and Favorites copies? Proposed: yes, after views,
   since they share the list.
2. Is "Not opened today" calendar-day or rolling 24 h? Proposed: calendar day, it matches the label.
3. Indent costs 16 px of title width per level; at the minimum sidebar width a depth-2 title
   loses about a quarter of its room. Capping drawn depth at 2 limits this; is 12 px enough?
4. Drag-to-reattach is left out. If families get reshuffled a lot, a "Make root" menu item may be
   needed sooner than drag support.

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Model and placement | `parentId`, `lastActiveAt`, insertion below parent, promotion on close, checkpoint round trip, tests; indent in the sidebar | S | Q3 | None |
| 2. Hover lines | Hover lines and breadcrumb tooltip | S | Light feel | None |
| 3. Closing | Close branch, others and stale; grouped closed history; Undo toast | M | Q2, Q4; light feel | None |
| 4. Go to view | Now the command palette's Views section (see README, Settled between designs) | XS | Q1 | None |
| 5. Family drag reorder | Moving a family with the existing view drag-reorder | M | Heavy feel | None |
