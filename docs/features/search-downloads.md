# Search downloads

Download every post of a Gelbooru search or a saved search to disk, as a plain folder (the
default) or as one ZIP file, in the Downloads folder or anywhere you choose. The files go only
there. Nothing is added to the library: no items, no favorites, no album, no stored originals. The
work runs as a durable task in the task bar, can be paused, and continues after a crash or restart,
for both the folder and the ZIP. A manifest inside the download carries Panbooru metadata, so
another Panbooru can import it.

Status: draft (13 December 2026). Nothing here is implemented. No mockups yet.

## What the owner asked for

- A general "download this search" action, and the same for saved searches.
- The files land in the Downloads folder or a folder the user picks, **not inside the
  application's data**.

Settled with the owner (13 December 2026):

- One-off downloads only. No "update" that later fetches what is new.
- Plain folder for everyday use, ZIP for huge downloads. Both can resume.
- The walk goes by id in batches; the view's sort does not matter for a download.
- The download carries Panbooru metadata so other Panbooru clients can import it.

## Where this stands today

- The spec treats saved searches as presets: "Save search preserves the query and filters as a
  reusable saved search, without downloading its results" (UI decisions, section on exploration
  sidebar items) and "Saved searches are presets, not downloaded collections" (design handoff).
  This design keeps that. Downloading is a separate action that writes files outside the library
  and stores nothing on the saved search.
- Explore can already select a whole query ("All 1,204 matching posts selected"), but
  `ExportService` answers `NOT_IMPLEMENTED` for a Gelbooru search descriptor. It also caps
  exports at 500 files and 2 GiB, and it only reads originals already stored in the library.
- Collection imports can walk a whole Gelbooru search page by page and resume after a crash, but
  they add the posts to Favorites or an album.
- The Export sheet ([interop-and-sharing.md](interop-and-sharing.md)) designs file name templates,
  tag sidecars, a destination row, ZIP64, and the `.panbooru` package that other Panbooru clients
  import. It works on an album or a selection.

So the workaround (import into an album, then export it) fills the library with posts that were
never wanted there. This feature closes that gap.

## Design

### Entry points

| Where | Control | Opens |
| --- | --- | --- |
| Explore, selection bar with the whole query selected | `Download originals` (the existing button) | Download sheet, scope = search |
| Explore, sidebar view row context menu | `Download all…` after `Save search` | Download sheet, scope = search |
| Saved page, saved search card context menu | `Download…` after `Create album` | Download sheet, scope = saved search |
| Command palette | `Download all results…` (exploration view, saved search) | Download sheet |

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
  default template for a search is `{id}.{ext}`, so names are stable and a continued download never
  produces duplicates. `{index}` is not offered: a search has no fixed order.
- **Which posts** (new row): `All` (default), or `Newest` with a number field (`500`). The faint
  line under it says the walk goes newest first whatever the view's sort is (see Paging below).
- **Videos**: `Include` (default when the media filter allows videos) or `Leave out`.
- **Save as**: `Folder` (default) or `ZIP file`, the destination path (middle-elided) and
  `Change…`. The default is `<Downloads>/<name>` or `<Downloads>/<name>.zip`, where the name is
  the saved search's name, or the query made file-safe. When the chosen folder already holds an
  unfinished download of the same search (its manifest matches), the faint line says `Continues the
  download in this folder; 812 posts already there are skipped`.
- **Footer**: the estimate at the left (`1,204 posts`, then a faint `size known after the first
  page`) and `Cancel` and `Download` at the right.

The sheet remembers format and options per workspace, like Export. Nothing is stored on the saved
search.

### Running

`Download` closes the sheet and adds a task: `Downloading “blue_sky”, 140 of 1,204`, determinate by
posts, with Pause and Cancel. A finished task shows a toast, `Downloaded 1,204 posts to
Downloads/blue_sky`, with a `Show` action that reveals the folder or the ZIP.

- **Posts already in the library** are copied from the original store (an APFS clone where the
  file system allows it, for folders) instead of being fetched again. Nothing about the library
  changes.
- **Other posts** are fetched through the backend's media path (`SafeFetcher`, destination policy,
  per-host rate limit, backoff on 429 and 5xx). QML never sees the upstream URL.
- md5 is checked against the post's md5 as the bytes stream; sha256 is computed on the way for the
  manifest. A mismatch counts as a failed attempt.
- **Pause** stops after the current file. Pause, a crash, sleep or quit all resume the same way
  (see Resuming).
- **Cancel** on a folder keeps the finished files (they are the user's files now) and writes the
  manifest for them. Cancel on a ZIP deletes it: half a ZIP is not usable. The cancelled card says
  how many posts were written or dropped.
- **Errors**: one post that fails three times is skipped and listed (`3 posts could not be
  downloaded`, with `Retry skipped`). `Disk full` and `Folder can't be written to` pause the task
  with a failed card; `Resume` continues once the cause is gone. A missing destination (an
  unplugged drive) is the same: paused, `Folder is not available`.

### Paging

Gelbooru caps deep paging: requests fail when `limit * pid > 20000`
([research](research/gelbooru-and-models.md)). Collection imports page with `pid` and so stop at
20,000 posts today. A download walks by id instead, in batches of 100: newest first with
`sort:id:desc`, each next batch asking for `id:<lastSeenId`. That has no depth limit, and the
cursor (the last id) is all the state a resume needs. The view's sort is ignored: order does not
matter in a folder, and Highest score and Random could not be walked past the cap anyway.
**(verify)** that `id:<N` combines with every query shape the app sends, including `{a ~ b}`
groups and the safe-mode and blacklist terms.

### Resuming

Every written file is recorded in the database, in the same transaction that advances the batch
cursor. That record is what makes both outputs resumable:

- **Folder**: each file is written as `<name>.part`, renamed when complete, and then recorded. On
  resume, leftover `.part` files are deleted and the walk continues from the cursor. A recorded
  file that is missing on disk is fetched again.
- **ZIP**: the archive is written as `<name>.zip.part`, entry by entry. Each entry's record holds
  what the ZIP's central directory needs: name, offset, CRC-32, sizes. The central directory sits
  at the end of a ZIP and is written only when the walk finishes, so an unfinished ZIP is not a
  valid archive, but the records are enough to finish it. On resume, the file is truncated to the
  end of the last recorded entry (anything written after it was not committed), and writing goes on
  from there. When the walk finishes, the manifest is added as the last entry, then the central
  directory and the ZIP64 end records, and the file is renamed to `<name>.zip`.

ZIP entries are **stored, not compressed** (the manifest and sidecars are deflated). Originals are
already compressed: on a sample of 186 library originals (418 MB; 140 JPEG, 40 PNG, 6 MP4), deflate
saved 1.5 %, and LZMA2 and zstd at their strongest settings under 2 %. Stored entries cost no
CPU, write at disk speed, and keep the offsets that resuming relies on simple. Search ZIPs always
use ZIP64, so they have no 4 GiB or 65,535-file limit.

### The manifest: importable Panbooru metadata

Every download carries one manifest: `.panbooru.json` at the top of the folder (hidden), or as
the last entry of the ZIP. Its format is `panbooru-download-1`, built on the per-post fields of the
`.panbooru` package from [interop-and-sharing.md](interop-and-sharing.md), so the same reader
handles both:

- The search descriptor (query, rating, media, posted dates). The blacklist is not written, since
  its tags can be personal, only how many posts it hid.
- Per post: source and id, md5, sha256, size, mime, dimensions, rating, score, tags by category,
  source URL, and `file`: the path of the original in this download (instead of the package's
  `files/<sha256>`), plus the names of its sidecars.

For a folder, the manifest is rewritten (to a temporary file, then renamed) on pause, cancel and
finish. During the run the database records are the truth, so a crash loses nothing.

**Importing into another Panbooru**: the interop Import sheet's Panbooru source accepts a download
folder or ZIP as well as a `.panbooru` file. It reads the manifest, dedupes as the interop design
does ((source, id), then md5, then sha256), takes tags from the manifest without asking Gelbooru,
and takes the originals from the folder or ZIP, checking sha256. Files listed in the manifest but
missing (deleted by hand) are fetched from Gelbooru, or skipped and counted when offline. The
receiver chooses Favorites, a new album or an existing album, as for a package.

The manifest also lets the sheet recognize an unfinished download in a folder the user picks
again.

### Safe mode and blacklist

- The query is resolved in the current workspace's mode when the task is queued. A safe workspace
  downloads General posts only, exactly as its view shows them.
- The tag blacklist is fixed when the task is queued and sent with every batch, also after a
  restart, as collection imports do.

### What may be written

The same whitelist as Export (`ExportRecord`): ids, md5, sha256, tags by category, rating, score,
dimensions, mime, source URL, and the Gelbooru post page URL built from the id. Never API keys, user
ids, stored file or sample URLs, request URLs, local library paths, or workspace names.

## Architecture fit

- **Pure logic (`src/core/`)**: the file name template from interop
  (`filenametemplate.{h,cpp}`), shared. New `downloadmanifest.{h,cpp}`: build, parse and
  validate `panbooru-download-1`. Native (not ported), with `tests/tst_downloadmanifest.cpp`.
- **Store (`src/store/`)**: a migration adding `search_downloads` (id, search descriptor, blacklist
  snapshot, safe flag, destination display path and absolute path, output kind, format, options
  JSON, limit, `last_id` cursor, written and skipped counts, total, state, error, timestamps) and
  `search_download_files` (download id, post id, file name, sidecar names, size, md5, sha256, and
  for ZIP output the entry's offset, CRC-32 and end offset).
- **Backend (`src/backend/jobs/`)**: `SearchDownloadService` (a `Service`), modeled on
  `CollectionImportService`: one batch at a time, oldest queued download first, the batch's file
  records and cursor committed in one transaction after its files are written, startup recovery of
  a claimed row (delete `.part` files, truncate the ZIP), pause, resume, cancel, retry, dismiss.
  Batch reads go through `GelbooruClient`. Library hits are found on `DbThread` by (source, id)
  and copied from `OriginalStore` on the thread pool; misses stream through `SafeFetcher` straight
  to disk, never fully in memory. Output goes through one small interface with a folder writer and
  a ZIP writer; `ZipWriter` gains ZIP64 (shared with interop) and an append mode that reopens a
  truncated `.part` with a known entry list. Sidecars and CBZ reuse the interop `exportformats/`
  writers over `ExportRecord`s. Progress goes to the task bar the way imports do, and
  `Backend::changed("downloads")` fires on every change.
- **Import**: `archiveimport.cpp` (or the interop receive path, whichever lands first) learns
  `panbooru-download-1` from a folder or a ZIP.
- **App (`src/app/`)**: `SearchDownloadController` (takes `BackendClient`), and the search scope
  in `collections/ExportSheet.qml`. QML gets the destination as a display string; the folder or
  file picker returns a path that the controller hands to the backend.
- **Invariants**: SQL only on `DbThread`; files are written on the thread pool; all network goes
  through `SafeFetcher`; nothing about the download is logged beyond the redacting logger's usual
  fields (no query with credentials, no URLs).
- **Compose (Android)**: out of scope here. The same service maps onto the Storage Access
  Framework there (the user picks a tree URI once), with the manifest unchanged.

Files touched (implementation): `src/core/downloadmanifest.*`, `src/store/migrations.cpp`,
`src/backend/jobs/searchdownload*`, `src/backend/jobs/zipwriter.*`,
`src/backend/jobs/exportformats/*` (shared with interop), `src/backend/jobs/archiveimport*`,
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
- **7z, or ZIP with LZMA or zstd**: under 2 % smaller on real originals (measured above), much
  slower to write, and a new dependency (libarchive or the 7-Zip SDK). 7z's solid blocks and its
  header at the end make resuming harder, and macOS has no built-in 7z support **(verify)**.
  Rejected; stored ZIP.
- **A journal file next to the ZIP for resuming**: works, but it is a second file to keep in step
  with the database. Rejected; the entry records live in `search_download_files`.
- **Rebuilding a broken ZIP by scanning its local headers**: possible without any records, but
  fragile with entries cut off mid-write. Rejected in favor of the records.
- **Update (later downloads of only the new posts)**: dropped by the owner. A download is one-off.
- **One `Downloader` download per post**: no durability, and thousands of task rows. Rejected.
- **Calling gallery-dl**: an external dependency, credentials handed to another tool, and no
  blacklist, safe mode or library reuse. Rejected.
- **Downloading in the view's sort order**: only Newest and Oldest can walk past 20,000 posts, and
  order means nothing in a folder. Rejected for the walk; the CBZ uses newest first.

## Risks and open questions

1. **Size estimate.** Gelbooru's post data may not carry the file size **(verify)**. If not, the
   estimate stays a post count until the first batch, then extrapolates from it. Is that enough,
   or should a HEAD request per post feed the estimate (more requests)?
2. **Rate limits.** A large download is many media requests in a row. One file at a time per host
   is the safe start; does Gelbooru tolerate two in parallel for authenticated users **(verify)**?
3. **A ZIP moved or edited while paused.** The size and modification time of the `.part` file are
   recorded at pause; if they changed, resume refuses and offers to start over.
4. **Folder choice on macOS.** The app is not sandboxed today, so a plain path works. If it ever is,
   the destination needs a security-scoped bookmark to resume after a restart.
5. Should **favorites lists** (`fav:<user>`), pools and other source kinds be downloadable the same
   way? They fit the descriptor, but `fav:` sees only about 25k posts.

## Phases

| Phase | Scope | Size |
| --- | --- | --- |
| 1 | `search_downloads` and `search_download_files`, `SearchDownloadService` with id paging, folder output with the `{id}.{ext}` template, the manifest, resume, task bar entry, the sheet from Explore's whole-query selection, the sidebar menu and saved search cards | M |
| 2 | ZIP output: ZIP64 and append mode in `ZipWriter`, truncate-and-continue resume | S to M |
| 3 | Importing a download folder or ZIP into another Panbooru (with the interop receive path) | S |
| 4 | Full template and all sidecar kinds, CBZ (with interop phase 1) | S, mostly shared with interop |
