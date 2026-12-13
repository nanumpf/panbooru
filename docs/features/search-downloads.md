# Search downloads

Download every post of a Gelbooru search or a saved search into a folder on disk: the Downloads
folder by default, or any folder you choose. The files go only there. Nothing is added to the
library: no items, no favorites, no album, no stored originals. The work runs as a durable task in
the task bar, survives a restart, and can be paused. A saved search remembers its folder, and
**Update** later fetches only the posts that are new since the last run.

Status: draft (13 December 2026). Nothing here is implemented. No mockups yet.

## What the owner asked for

- A general "download this search" action, and the same for saved searches.
- The files land in the Downloads folder or a folder the user picks, **not inside the
  application's data**.

## Where this stands today

- The spec treats saved searches as presets: "Save search preserves the query and filters as a
  reusable saved search, without downloading its results" (UI decisions, section on exploration
  sidebar items) and "Saved searches are presets, not downloaded collections" (design handoff).
  This design keeps that. A saved search stays a preset. Downloading is a separate action that
  writes files outside the library and leaves no trace in it, apart from the folder remembered on
  the saved search.
- Explore can already select a whole query ("All 1,204 matching posts selected"), but
  `ExportService` answers `NOT_IMPLEMENTED` for a Gelbooru search descriptor. It also caps
  exports at 500 files and 2 GiB, and it only reads originals already stored in the library.
- Collection imports can walk a whole Gelbooru search page by page and resume after a crash, but
  they add the posts to Favorites or an album.
- The Export sheet ([interop-and-sharing.md](interop-and-sharing.md)) designs file name templates,
  tag sidecars and a destination row. It works on an album or a selection.

So the workaround (import into an album, then export it) fills the library with posts that were
never wanted there. This feature closes that gap.

## Design

### Entry points

| Where | Control | Opens |
| --- | --- | --- |
| Explore, selection bar with the whole query selected | `Download originals` (the existing button) | Download sheet, scope = search |
| Explore, sidebar view row context menu | `Download all…` after `Save search` | Download sheet, scope = search |
| Saved page, saved search card context menu | `Download…` after `Create album` | Download sheet, scope = saved search |
| Saved page, card of a saved search that has downloaded before | `Update download` | Starts at once, no sheet |
| Command palette | `Download all results…` (exploration view) and `Update download` (saved search) | As above |

With a hand-picked selection, `Download originals` keeps its current behavior: one ZIP to
Downloads. Only a whole-query selection opens the sheet, because only then can the count be large
and the posts be unknown to the library.

### Download sheet

It is the Export sheet with a **search scope**: the same `PbDialog`, the same rows, fewer formats.

- **Title**: `Download “blue_sky rating:general”` (the view's query, or the saved search's name),
  followed by a faint count: `1,204 posts`. The count comes from Gelbooru's `count` with the
  workspace's blacklist and safe-mode rewrite applied, so it matches the view.
- **Format picker**: `Files` (default) and `CBZ`. `Web gallery` and `Panbooru` are album formats
  and stay hidden for a search.
- **Files**: the same file name template, live preview and tag-file checkboxes as Export. The
  default template for a search is `{id}.{ext}`, so names are stable across runs and Update never
  produces duplicates. `{index}` is not offered: a search has no fixed order.
- **Which posts** (new row): `All` (default), or `Newest` with a number field (`500`). The faint
  line under it says the walk goes newest first whatever the view's sort is (see Paging below).
- **Videos**: `Include` (default when the media filter allows videos) or `Leave out`.
- **Save as**: `Folder` (default) or `ZIP file`, the destination path (middle-elided) and
  `Change…`. The default is `<Downloads>/<folder name>`, where the folder name is the saved search's
  name, or the query made file-safe. When the folder already holds an earlier download of the same
  search (its manifest matches), the faint line says `Continues the download in this folder; 812
  posts already there are skipped`.
- **Footer**: the estimate at the left (`1,204 posts`, then a faint `size known after the first
  page`) and `Cancel` and `Download` at the right.

The sheet remembers format and options per workspace, like Export. A saved search also remembers
its destination folder, its template and its options; they prefill the sheet next time.

### Running

`Download` closes the sheet and adds a task: `Downloading “blue_sky”, 140 of 1,204`, determinate by
posts, with Pause and Cancel. A finished task shows a toast, `Downloaded 1,204 posts to
Downloads/blue_sky`, with a `Show` action that reveals the folder.

- **Posts already in the library** are copied from the original store (an APFS clone where the
  file system allows it) instead of being fetched again. Nothing about the library changes.
- **Other posts** are fetched through the backend's media path (`SafeFetcher`, destination policy,
  per-host rate limit, backoff on 429 and 5xx). QML never sees the upstream URL.
- Each file is written as `<name>.part` and renamed when complete. Its sidecars follow.
- **Pause** stops after the current file. **Cancel** stops, deletes the current `.part` file and
  keeps finished files: they are the user's files now. The failed or cancelled card says how many
  were written.
- **Errors**: one post that fails three times is skipped and listed (`3 posts could not be
  downloaded`, with `Retry skipped`). `Disk full` and `Folder can't be written to` pause the task
  with a failed card; `Resume` continues once the cause is gone. A missing destination folder (an
  unplugged drive) is the same: paused, `Folder is not available`.

### Update (saved searches)

After a first run, the saved search's card gains a small download badge and the `Update download`
action. Update fetches only posts with an id higher than the highest id the last run finished
with (`id:>N` added to the query) and writes them into the same folder with the same options.
It never deletes files, also not for posts that left the search or were deleted on Gelbooru.

If the folder is gone, Update opens the sheet with the folder row flagged instead of starting.

### The folder manifest

Each download folder gets one hidden file, `.panbooru-download.json`:

- `format: "panbooru-download-1"`, the query descriptor (query, rating, media, posted dates; never
  the blacklist values, which can be personal; only a hash of them), template and options.
- Per written file: post id, md5, the file name, and the names of its sidecars.
- `highestId`: the newest post id of the last walk that finished. The walk goes newest first, so
  this is the first id it saw; it is written only when the walk completes.

The manifest makes a folder self-describing: continuing a cancelled run, Update, and opening the
sheet on a folder that already holds a download all read it. Posts whose id is in the manifest and
whose file still exists are skipped. A file the user deleted by hand is downloaded again on the
next continue, but not on Update (Update only looks above `highestId`).

For a ZIP destination there is no folder to continue into: a cancelled ZIP run is deleted, and
Update is not offered for ZIP downloads.

### Paging

Gelbooru caps deep paging: requests fail when `limit * pid > 20000`
([research](research/gelbooru-and-models.md)). Collection imports page with `pid` and so stop at
20,000 posts today. A download walks by id instead: newest first with `sort:id:desc`, each next
page asking for `id:<lastSeenId`. That has no depth limit, and the cursor (the last id) is all
the state a resume needs. It is also why the sheet does not offer the view's sort: Highest score
and Random cannot be walked past the cap, and a folder has no order anyway. **(verify)** that
`id:<N` combines with every query shape the app sends, including `{a ~ b}` groups and the
safe-mode and blacklist terms.

### Safe mode and blacklist

- The query is resolved in the current workspace's mode when the task is queued. A safe workspace
  downloads General posts only, exactly as its view shows them.
- The tag blacklist is fixed when the task is queued and sent with every page, also after a
  restart, as collection imports do.
- Update uses the mode and blacklist of the workspace it is started from, not the first run's. The
  sheet is skipped only when both are unchanged; otherwise it opens with a faint line saying what
  differs.

### What may be written

The same whitelist as Export (`ExportRecord`): ids, md5, tags by category, rating, score,
dimensions, mime, source URL, and the Gelbooru post page URL built from the id. Never API keys, user
ids, stored file or sample URLs, request URLs, local library paths, or workspace names.

## Architecture fit

- **Pure logic (`src/core/`)**: the file name template from interop
  (`filenametemplate.{h,cpp}`), shared. New `downloadmanifest.{h,cpp}`: parse, merge and serialize
  the manifest, and decide skip or write per post. Native (not ported), with
  `tests/tst_downloadmanifest.cpp`.
- **Store (`src/store/`)**: a migration adding `search_downloads` (id, query descriptor, blacklist
  snapshot, safe flag, destination display path and absolute path, format, options JSON, limit,
  `last_id` cursor, written and skipped counts, total, state, error, timestamps) and
  `download_folder` plus `download_options` columns on `saved_searches`.
- **Backend (`src/backend/jobs/`)**: `SearchDownloadService` (a `Service`), modeled on
  `CollectionImportService`: one page at a time, oldest queued download first, the page's cursor
  committed in one transaction after its files are written, startup recovery of a claimed row,
  pause, resume, cancel, retry, dismiss. Page reads go through `GelbooruClient`. Library hits are
  found on `DbThread` by (source, id) and copied from `OriginalStore` on the thread pool; misses
  stream through `SafeFetcher` straight to the `.part` file, never fully in memory. Sidecars and
  CBZ reuse the interop `exportformats/` writers over `ExportRecord`s. Progress is reported to
  the task bar the way imports are, and `Backend::changed("downloads")` fires on every change.
- **App (`src/app/`)**: `SearchDownloadController` (takes `BackendClient`), and the search scope
  in `collections/ExportSheet.qml`. QML gets the destination as a display string; the folder
  picker returns a path that the controller hands to the backend.
- **Invariants**: SQL only on `DbThread`; files are written on the thread pool; all network goes
  through `SafeFetcher`; nothing about the download is logged beyond the redacting logger's usual
  fields (no query with credentials, no URLs).
- **Compose (Android)**: out of scope here. The same service maps onto the Storage Access
  Framework there (the user picks a tree URI once), with the manifest unchanged.

Files touched (implementation): `src/core/downloadmanifest.*`, `src/store/migrations.cpp`,
`src/backend/jobs/searchdownload*`, `src/backend/jobs/exportformats/*` (shared with interop),
`src/backend/backend.*` (service wiring), `src/app/searchdownloadcontroller.*`,
`collections/ExportSheet.qml`, `pages/ExplorePage.qml`, `pages/SavedPage.qml`,
`sidebar/Sidebar.qml`, the task bar and command palette entries, and `tests/`.

## Alternatives considered

- **Import into an album, then export**: works today but fills the library with posts the user
  never wanted there, and the originals are stored twice. Rejected; it is what this feature
  replaces.
- **Lift `ExportService`'s limits and accept Gelbooru descriptors there**: an export is one
  synchronous run with no durable state, so a 30,000-post download would restart from zero after a
  crash or a sleep. Rejected; the export writers are reused, not the run model.
- **One `Downloader` download per post**: no durability, and thousands of task rows. Rejected.
- **Calling gallery-dl**: an external dependency, credentials handed to another tool, and no
  blacklist, safe mode or library reuse. Rejected.
- **Keeping the folder in sync (deleting files that left the search)**: deleting user files on a
  remote change is surprising, and a tag edit upstream would remove files. Rejected; Update only
  adds.
- **Downloading in the view's sort order**: only Newest and Oldest can walk past 20,000 posts, and
  order means nothing in a folder. Rejected for the walk; the CBZ uses newest first.

## Risks and open questions

1. **Size estimate.** Gelbooru's post data may not carry the file size **(verify)**. If not, the
   estimate stays a post count until the first page, then extrapolates from it. Is that enough, or
   should a HEAD request per post feed the estimate (more requests)?
2. **Rate limits.** A large download is many media requests in a row. One file at a time per host
   is the safe start; does Gelbooru tolerate two in parallel for authenticated users **(verify)**?
3. **Update and changed tags.** A post whose tags changed upstream so that it now matches, but
   whose id is below `highestId`, is never picked up by Update. Offer an occasional `Check all`
   that walks the whole search again and fills gaps from the manifest?
4. **Folder choice on macOS.** The app is not sandboxed today, so a plain path works. If it ever is,
   the remembered folder needs a security-scoped bookmark.
5. **Large ZIPs** need the ZIP64 work from the interop design. Until then, ZIP output is limited to
   4 GiB and 65,535 entries, and the sheet should say so.
6. Should **favorites lists** (`fav:<user>`), pools and other source kinds be downloadable the same
   way? They fit the descriptor, but `fav:` sees only about 25k posts.

## Phases

| Phase | Scope | Size |
| --- | --- | --- |
| 1 | `search_downloads` table, `SearchDownloadService` with id paging, Files format with the `{id}.{ext}` template and JSON sidecars, folder destination, task bar entry, the sheet from Explore's whole-query selection and the sidebar menu | M |
| 2 | Saved searches: remembered folder and options, the manifest, continue and Update, card badge, command palette entries | S |
| 3 | Full template and all sidecar kinds (with interop phase 1), CBZ, ZIP destination (with ZIP64) | S to M, mostly shared with interop |
