# Album info, storage overview and the Tasks page

Three related views, kept apart on purpose: an **album info panel** on each album page (size,
sharing, contents), a **Storage** page for the whole library (disk use by kind, albums by size,
growth), and a **Tasks** page that lists every background job, including failed and recently
finished ones. None of them adds a sidebar destination.

## What the owner asked for

> Disk use per album is something I'd like to see in an individual info panel per album, not
> nested deep in settings. But things like overall disk usage, a chart of which albums use most
> space would be cool to have. I think having a separate job list would be nice, where you could
> see failed jobs and running jobs, which I think would be best to separate from the library
> stats.

Constraints from the spec: background tasks show as the progress strip at the sidebar bottom,
with a popover above it (UI Decisions 13); the strip hides when idle; failed tasks stay until
retried or dismissed; collection-import task UI shows metadata-added counts and **no media
download counts or media-state filters** (spec 12.2). Disk status must separate retained
originals from cache and temporary work (spec 12.1). F13/F20: one original per content hash,
shared by every album and Favorites that contain the post.

## Definitions (dedup)

Every byte figure is computed over distinct `media_objects`, never per membership.

- **On disk** (album): bytes of the distinct originals of its posts that are ready locally.
- **Only in this album** (exclusive): bytes of originals referenced by no other album and not
  favorited. This is what deleting the album (and letting cleanup run) would free.
- **Shared with other albums**: On disk minus exclusive. Includes posts also in Favorites.
- **Not downloaded**: posts in the album with metadata but no ready original (queued, failed,
  deleted upstream before download). A count, not bytes.
- Library **total** counts each object once, so the sum of album sizes is larger than the total;
  the Storage page says "Shared" instead of pretending the bars add up.
- **Only in Favorites**: originals favorited and in no album.

## Design

### Album info panel

![Album page with the info panel](img/library-stats-and-jobs-album-info.png)

- Opened by a `panel` icon button ("Album info") in the album header, left of the safe-mode
  shield. Same icon as the viewer's details toggle, same meaning. `I` also toggles it while the
  gallery has focus (as in the viewer). Open/closed is remembered per album.
- A 330 px right panel in the sidebar's color with a hairline, taking width from the gallery
  (the justified layout reflows, keeping its scroll anchor). Close button top right.
- Contents, top to bottom: a small cover fan and the post count; **Disk** with a two-part bar
  (exclusive light, shared dark) and On disk / Only in this album / Shared with other albums /
  Not downloaded; Created, Last added, Posted (year range of `postedAt`), Videos; **Top
  artists** and **Top characters** (3 and 2 rows, category colors, counts right; clicking a name
  runs that tag as the album search); **Metadata** status with the refresh button and "6 deleted
  on Gelbooru" link (see metadata-refresh.md); a **Storage overview** link.
- Loading: figures show "—" and fill in as one reply; the panel never blocks the gallery. An
  empty album shows the placeholder fan, "Empty", and only Created. Error: one muted line
  "Couldn't read album details" with Retry.
- Safe workspace: every figure counts visible posts only (SAFE-MODE-PLAN rule 6). Bytes are
  computed over visible items too, so they don't hint at hidden content.
- Favorites gets the same panel (title "Favorites info", no Created).

### Storage page

![Storage page](img/library-stats-and-jobs-storage.png)

**Where it lives:** its own page, not in the sidebar. Reached from the Albums page header
("Storage" quiet button), Settings > Library > Show storage, and the album info panel. Justification: it is
looked at occasionally, so it does not earn a permanent sidebar row; but a chart inside a long
settings scroll is the "nested deep in settings" the owner rejected. A back button returns to
where it was opened from.

- **Total** in large type, with free space on the disk, and **Show in Finder** (Files on Linux).
- One stacked bar: Originals, Thumbnails and previews (derivatives, evictable), Database
  (`library.sqlite` + WAL), Temporary (`tmp/`). Legend with sizes beneath. Colors: `#9cb5dd`
  (the task meter blue), `Theme.green`, `Theme.yellow`, gray.
- Counts: Saved posts, Originals on disk, Not downloaded, Favorites (bytes), Only in Favorites.
- **Albums by size**: top 7 by total, each row with the sidebar thumbnail, name, a bar split into
  exclusive and shared, and the total. "Show all 23 albums" expands the list in place. Clicking a
  row opens the album. No pie or treemap: horizontal bars compare sizes honestly and stay calm.
- **Added per month**: 12 bars of bytes added; the current month is drawn darker (incomplete).
  Based on `album_items.added_at`/`favorites.favorited_at` of first retention, so it needs no
  new history table.
- Clearing the thumbnail cache stays in Settings (it is a setting-like action), not here.
- Empty library: the bar is empty and the page says "Nothing saved yet." Figures compute
  asynchronously on `DbThread` and the file system walk runs on a worker; until they arrive the
  numbers show "—" without a spinner, except the album list which shows one `Spinner`.

### Tasks page

![Tasks page](img/library-stats-and-jobs-tasks.png)

A full list of background work, separate from Storage. Not in the sidebar: the task strip is its
entrance (below), plus Settings > Downloads "Task history".

- **Running** (with queued items below them in the same group, state text "Queued"): the
  existing `TaskCard`s at page width, identical to the popover, with Pause / Cancel.
- **Failed**: one compact row per failure with the post thumbnail (or task icon), what failed,
  the reason in red (the same safe error strings as today), when, and **Retry** / **Dismiss**.
  "Gelbooru no longer has this file" has no Retry. Header: **Retry all**, **Dismiss all**.
- **Finished, last 7 days**: completed imports, refreshes, backups and exports with their
  summary ("1,104 posts added"), time, and an action where one exists (Review). Original
  downloads are not listed one by one here (thousands of rows); they appear only as failures.
- Header action: **Pause imports** / Resume imports, same as the popover's Pause all.
- Empty: "No tasks in the last 7 days." Safe workspace: rows for unsafe items are left out
  (as `JobService::list` already does).

### Task strip popover

![Task popover with the All tasks link](img/library-stats-and-jobs-popover.png)

The popover is unchanged except one footer row, **All tasks**, that opens the Tasks page and
closes the popover. The strip keeps its rules: shown while anything runs or failed, red over
green, hidden when idle. Since failures keep the strip visible, failed jobs are always one click
away; history after a quiet period is reached from Settings.

## Behavior and rules

- Sizes are never stored as totals that can drift; they are computed from `media_objects.byte_size`
  joined to memberships, cached in memory per library revision, recomputed on `changed`.
- File sizes for derivatives, database and tmp come from a directory walk on a worker thread,
  at most once a minute while the Storage page is open.
- No media download counts appear in collection-import cards (spec). "Not downloaded" lives in
  album info and Storage, which are library views, not task UI.
- Finished task history keeps 7 days or 200 rows, whichever is smaller.

## Architecture fit

- **Library service** `library/stats.{h,cpp}` on `DbThread`: `albumStats(albumId, safeOnly)`,
  `libraryStats(safeOnly)`; one query each with `count(distinct media_id)` and
  `sum(byte_size)` over distinct objects; exclusive = objects whose only reference is this album.
  The needed indexes exist (`album_items_item`; `favorites.item_id` is the primary key).
- **Disk walk** in `backend/media` (`StorageScanner`), worker thread, no SQL.
- **Jobs**: `JobService::list` gains `finished` (new `task_history` table: id, kind, title,
  summary, finished_at, state), written when an import, refresh, backup or export ends. Failed
  original-download rows already exist in `jobs`.
- **App**: `AlbumInfoController`, `StorageController`, `TasksModel` (extends `JobsModel`). QML:
  `collections/AlbumInfoPanel.qml`, `pages/StoragePage.qml`, `pages/TasksPage.qml`,
  `CollectionView.qml` (header button, panel slot), `TaskList.qml` (footer), Router entries
  `storage` and `tasks`.
- Migration 7: `CREATE TABLE task_history (...)`. Append-only.
- GUI never blocks: every figure arrives by callback; QML never sees file paths except through
  the Show in Finder action, which the backend performs.

## Alternatives considered

- **Storage as a Settings section.** Fine for numbers, poor for the chart; rejected per the
  owner. Settings keeps a one-line summary and a link.
- **Album size on album cards.** Adds a number to every card; the owner wanted it in a panel.
- **Tasks inside Storage.** Owner wants them separate.
- **A persistent "Tasks" sidebar row.** Conflicts with the spec's minimal sidebar and the
  hide-when-idle strip.
- **Treemap of albums.** Pretty, but sizes with sharing overlap; bars with an exclusive/shared
  split say it truthfully.

## Risks and open questions

1. Is "Only in this album" understood as "freed if deleted"? Favorites membership also keeps
   files, so the hint should say so in a tooltip.
2. Should the Albums page header get a "Storage" button, or is Settings + album info enough?
3. History length for finished tasks (7 days proposed).
4. The directory walk on very large derivative caches: cap with a cached figure updated by the
   derivative service instead of walking, if the walk is slow.

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Album info | Stats queries and the album info panel | M | Q1; light feel | `invariant` (safe-mode counts) |
| 2. Storage page | Bars, albums by size, growth chart, directory walk | M | Q2, Q4; light feel | None |
| 3. Tasks page | Task history table, Tasks page, popover footer | M | Q3; light feel | `migration` |
