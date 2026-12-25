# Search downloads

Download every post of a search or a saved search, on Gelbooru or another booru, into a plain folder on disk, in the
Downloads folder or anywhere you choose. The files go only there. Nothing is added to the library:
no items, no favorites, no album, no stored originals. The work runs as a durable task in the task
bar, can be paused, and continues after a crash or restart. A manifest in the folder carries
Panbooru metadata, so another Panbooru can import the folder.

Status: implemented (13 December 2026, [plan](../superpowers/plans/2026-12-13-search-downloads.md)).
What changed while building it is under [Built](#built) at the end. Since December 2026 a download
belongs to one booru (see [Other boorus](#other-boorus)).

## What the owner asked for

- A general "download this search" action, and the same for saved searches.
- The files land in the Downloads folder or a folder the user picks, **not inside the
  application's data**.

Settled with the owner (13 December 2026):

- One-off downloads only. No "update" that later fetches what is new.
- **Folder output only.** No ZIP, and so no CBZ either (a CBZ is a ZIP).
- The walk goes by id in batches; the view's sort does not matter for a download.
- The folder carries Panbooru metadata so other Panbooru clients can import it.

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
- The Export sheet ([interop-and-sharing.md](interop-and-sharing.md)) designs file name templates
  and tag sidecars. It is not built yet; this feature builds the template and sidecar logic, and
  Export reuses it later.

So the workaround (import into an album, then export it) fills the library with posts that were
never wanted there. This feature closes that gap.

## Design

### Entry points

| Where | Control | Opens |
| --- | --- | --- |
| Explore, selection bar with the whole query selected | `Download originals` (the existing button) | Download sheet |
| Explore, sidebar view row context menu | `Download all…` after `Save search` | Download sheet |
| Saved page, saved search card context menu | `Download…` after `Create album` | Download sheet |
| Albums page tool row | `Import download…` before `Create album` | Folder picker, then the import sheet |

With a hand-picked selection, `Download originals` keeps its current behavior: one ZIP to
Downloads, from `ExportService`. Only a whole-query selection of a view on a booru opens the sheet.
The command palette is not built yet; when it is, it gets `Download all results…` for an
exploration view or a saved search.

### Download sheet

A `PbDialog` (560 px wide).

- **Title**: `Download “blue_sky rating:general”` (the view's query, or the saved search's name).
- **File names**: a template field and a live preview of the first three posts the view has
  loaded. The default template is `{id}.{ext}`, so names are stable and a continued download never
  produces duplicates. Tokens: `{id} {md5} {ext} {rating} {score} {width} {height}` and the tag
  tokens `{artist} {character} {copyright} {meta} {general}` with the options `:n=2` (first N
  tags), `:sep=+` and `:max=40`. A faint line under the field lists the tokens. Under the preview
  one quiet line: `Names are unique` with a green check, or, in `Theme.yellow`, `Without {id} or
  {md5} names can repeat; “ (2)” is added`. An empty token drops the separator that follows it
  (`kantoku - 10377120.mp4`, not `kantoku -  - 10377120.mp4`). Coloring tokens by tag category
  and the token popover belong to the Export sheet and come with it.
- **Tag files**: `JSON` (gallery-dl-shaped, on by default), `XMP` (digiKam, darktable, Lightroom)
  and `Text` (one tag per line with namespaces, for Hydrus). Sidecars are named
  `<file>.json|.xmp|.txt`. Below them, `Embed tags in JPEG, PNG, GIF and MP4 files`, on by default (see
  [Embedded tags](#embedded-tags)).
- **Limit**: every post by default; a checkbox `Only the newest [500] posts` limits it
  (newest by id, whatever the view's sort is; see Paging below).
- **Videos**: a checkbox `Include videos`, on by default (off adds `-video` to the query).
- **Folder**: the destination path (middle-elided) and `Change…`. The default is
  `<Downloads>/<name>`, where `<Downloads>` is the folder from Settings › Downloads and the name is
  the saved search's name, or the query made file-safe. When the folder already holds a Panbooru
  download, the faint line says `This folder already holds 812 downloaded posts; they are
  skipped`.
- **Footer**: `Cancel` and `Download` at the right.

The sheet remembers the template, tag files, videos choice and the last parent folder (Prefs).
Nothing is stored on the saved search.

### Running

`Download` closes the sheet and adds a task card: title `Download “blue_sky”`, detail `140 of
1,204` and the bytes written, determinate by posts, with Pause and Cancel. When it finishes, a
toast says `Downloaded 1,204 posts to blue_sky`, with `Show in Finder` (`Show in folder` elsewhere)
that reveals the folder. The finished card stays in the task popover with `Show` and `Dismiss`.

- **Posts already in the library** are copied from the original store (`QFile::copy`, which
  clones on APFS) instead of being fetched again. Nothing about the library changes.
- **Other posts** are fetched through the backend's media path (`SafeFetcher` with
  `FetchKind::Media`, destination policy, rate-limit backoff). QML never sees the upstream URL.
  One file at a time.
- The bytes are checked against the post's md5 from its booru; sha256 is computed for the manifest.
  A mismatch counts as a failed attempt.
- **Pause** stops after the current file. Pause, a crash, sleep or quit all resume the same way
  (see Resuming).
- **Cancel** keeps the finished files (they are the user's files now) and writes the manifest for
  them. The task leaves the list.
- **Errors**: a post that fails three times is skipped and recorded. When the walk is through,
  the task waits a few seconds and tries the skipped posts once more (as `Retry skipped` would)
  before it finishes. What still fails stays skipped; the finished card says `3 posts could not be
  downloaded` and offers `Retry skipped`. `Disk full`, `Folder can't be written
  to` and `Folder is not available` (an unplugged drive) stop the task as a failed card; `Retry`
  continues from where it stopped. So does `The library can't be written to`, when the library's own
  disk is full; that end of the task is stored as soon as the library takes writes again. A rate
  limit is waited out, not counted as an attempt; Pause and Cancel end the wait at once.
- **Failed tag lookups** are asked again, so a passing failure does not leave a file's tags
  uncategorized. On Gelbooru, where one request covers the batch, a lookup that keeps failing stops
  the task like a failed batch request. On another booru each post asks up to three times and waits
  out up to six rate limits or server errors; then its file is written with the categories known,
  the other tags uncategorized. Once three posts of a batch ended that way, the rest of the batch
  asks only once, so a booru without a working tag list can still be downloaded from.

### Other boorus

A download belongs to the booru of the view or saved search it started from, and keeps it for its
whole life. It never falls back to another booru.

- Every batch, tag lookup, file record, sidecar and manifest entry is that booru's. The sidecar's
  `source` and the manifest's per-post source name it, and the post page URL is that booru's.
- On another booru the query is translated to its syntax, as in interactive search. Each reply is
  checked locally against the ratings and the blacklist, since the site may not apply them.
- Other boorus' tag categories are asked per post, one tag at a time with caps. Tags over the caps
  stay uncategorized in the sidecars and the manifest. On rule34.xxx one request with
  `fields=tag_info` brings a whole batch's tags, so its posts ask none one by one.
- A post whose file is already in the library, from any booru with the same md5, is copied from the
  original store instead of fetched.
- If the booru is switched off, removed, or its key is missing or rejected while the task runs, the
  task fails with a message that names the booru. Nothing else stops. `Retry` continues where it
  stopped once the booru is usable again. A removed booru stays failed until it is added again.
- A safe workspace can only start a download on Gelbooru.
- A Multi-Booru search can't be downloaded or added as a whole: `Download all…`, `Download…`, `Create
  album` and the selection bar's `Select all` are not offered for it. The Select all shortcut selects
  the loaded posts, and downloading or adding those works as usual.

### Paging

Gelbooru caps deep paging: requests fail when `limit * pid > 20000`
([research](research/gelbooru-and-models.md)). Collection imports page with `pid` and so stop at
20,000 posts today. A download walks by id instead, in batches of 100: newest first with
`sort:id:desc`, each next batch asking for posts below the last id it saw. The id bound is merged
with the posted-date window's upper bound into one `id:<N` term (the app already sends `id:>=`
and `id:<` together). Any `sort:` term of the user's query is dropped. That has no depth limit,
and the cursor (the last id) is all the state a resume needs. **(verify)** that the id terms
combine with `{a ~ b}` groups and with a query that has its own `id:` terms.

### Resuming

Every file is recorded in the database right after it is renamed into place, and each batch's
cursor is committed when the batch is done.

- Each file is written as `<name>.panbooru-part` and renamed when complete. On resume, leftover
  `.panbooru-part` files in the folder are deleted and the walk continues from the cursor; posts
  already recorded are skipped.
- A crash between the rename and the record leaves a finished file without a record. When a
  target name already exists and its md5 is the post's md5, the file is adopted (recorded, not
  written again). The same rule adopts the files of an earlier download into the same folder.
- A target name that exists with other content gets ` (2)`, ` (3)`, ….

### Embedded tags

Apps like macOS Photos read keywords only from inside a file and ignore sidecars, so by default the
download also writes the XMP of the `.xmp` sidecar into each file it can, as one block:

| Format | Where the XMP goes |
| --- | --- |
| JPEG | an APP1 segment after the leading APP0/APP1 segments |
| PNG | an `iTXt` chunk (`XML:com.adobe.xmp`) after the IHDR |
| GIF (89a) | an `XMP DataXMP` application extension with the XMP spec's 258-byte trailer, after the global color table |
| MP4 | a top-level XMP `uuid` box appended at the end, so no offset inside the file moves and the video is never read whole |

The XMP carries `dc:subject`, `digiKam:TagsList`, `lr:hierarchicalSubject` and `xmp:Identifier`
(`md5:<hex>`, `gelbooru:<id>`; the sidecar carries them too). The format is recognized from the
file's first bytes.

- **Reversible.** Nothing else in the file changes, and a file that already carries XMP is
  written as it is. Removing the block gives back the original bytes, so the original md5 still
  identifies the file: resuming adopts an embedded file when its bytes without the block match the
  post's md5, and the folder import strips the block before checking sha256 and stores the true
  original.
- **Who reads it.** macOS ImageIO, and so Photos, reads the JPEG and PNG keywords (checked 14
  December 2026). It ignores XMP in GIF, and AVFoundation ignores the MP4 `uuid` box; those
  serve tools that read standard XMP (exiftool, digiKam, Adobe Bridge and Premiere).
- **Other formats** (WebM, WebP, GIF87a) are written unchanged; their sidecars still work. WebM
  has no XMP (Matroska tags would need its index rewritten), and Photos does not import it.
- The manifest marks such a post `"embedded": true`; its md5, sha256 and size describe the
  original. An older Panbooru that does not know the flag skips those files on import.
- The changed bytes no longer match the post's md5 upstream, which matters to tools that look a
  file up by its hash; turn the option off for byte-exact copies.

### The manifest: importable Panbooru metadata

Every download folder holds one hidden manifest, `.panbooru.json`, format `panbooru-download-1`:

- The search descriptor (query, rating, media, posted dates). The blacklist is not written, since
  its tags can be personal.
- Per post: source and id, md5, sha256, size, mime, width, height, rating, score, tags by category,
  the Gelbooru post page URL built from the id, and `file`: the original's name in the folder,
  plus the names of its sidecars, and `embedded: true` when the file carries embedded tags.

The manifest is rewritten (to a temporary file, then renamed) after every batch and on pause,
cancel and finish, from the database records. Posts already in an earlier manifest of the folder
are kept in it.

**Importing into another Panbooru**: `Import download…` on the Albums page picks a folder, reads
its manifest and shows a sheet with the counts (`1,204 posts`, `41 already in your library`) and
the destination: `Favorites`, or an album by name (an existing album, or a new one; the default
name is the download's). The import runs on the archive import path: a post that is already saved
joins the collection as the item it is, and so does a file already saved from another booru (same
md5, never between two posts of one booru). A post saved with another file (both md5s known, and
different) keeps it, and the folder's file becomes an item of its own. Tags come from the manifest, and originals come from the
folder, checked against sha256. In a safe workspace a new album is marked "Show in safe mode", as
every album created there. A file listed in the manifest but missing from the folder is skipped and counted;
it is not fetched from Gelbooru.

### Safe mode and blacklist

- The query is frozen when the task is queued: the safe-mode rewrite of the current workspace (a
  safe workspace downloads General posts only, as its view shows them) and the blacklist terms of
  the workspace's current list (none when the view's blacklist is switched off). A resumed task
  sends the same query.
- A running download looks up its posts' tags whatever workspace is open, like its posts and files.
  Only the lookups of a safe workspace itself are limited to Gelbooru.
- A safe workspace's task list shows only downloads queued in a safe workspace.

### What may be written

The same whitelist as Export (`ExportRecord` in the interop design): ids, md5, sha256, tags by
category, rating, score, dimensions, mime, size, and the Gelbooru post page URL built from the
id. Never API keys, user ids, stored file or sample URLs, request URLs, local library paths, or
workspace names.

## Architecture fit

- **Pure logic (`src/core/`)**: `filenametemplate` (parse, render, safe names, unique names),
  `sidecars` (JSON, XMP, text), `embedxmp` (embed and strip XMP in JPEG, PNG, GIF and MP4), `downloadmanifest` (build and parse `panbooru-download-1`),
  `downloadquery` (frozen query, batch tags). Native, with Qt Test tables.
- **Store (`src/store/`)**: migration 9 adds `search_downloads` and `search_download_files`.
- **Backend (`src/backend/downloads/`)**: `SearchDownloadStore` (SQL on `DbThread`) and
  `SearchDownloadService`, modeled on `CollectionImportService`: one batch at a time, startup
  recovery, pause, resume, cancel, retry, dismiss. Batch reads through `GelbooruClient`, tag
  categories through `SourceService::lookupTags`, files on a thread pool, media through
  `SafeFetcher`. `JobService::list` carries a `searchDownloads` array next to `imports`.
- **Import**: `ArchiveImportService::importDownloadFolder` reuses `applyArchiveItem`.
- **App (`src/app/`)**: `SearchDownloadsController` (QML element, takes `BackendClient`),
  `TaskLogic` cards for downloads, `explore/DownloadSheet.qml`, `collections/ImportDownloadSheet.qml`.
- **Invariants**: SQL only on `DbThread`; files are written off the GUI thread; all network goes
  through `SafeFetcher`; no URL, path or credential in logs.
- **Compose (Android)**: out of scope here. Migration 9 is copied into the Compose store, as every
  migration is.

## Alternatives considered

- **Import into an album, then export**: fills the library with posts the user never wanted there.
  Rejected; it is what this feature replaces.
- **Lift `ExportService`'s limits and accept Gelbooru descriptors there**: an export is one
  synchronous run with no durable state. Rejected.
- **ZIP output** (and CBZ): considered with a resumable writer (entry records in the database,
  truncate and continue). Dropped by the owner; a folder is what is used day to day, and a folder
  can be compressed afterwards. Measured on 186 library originals (418 MB): deflate saved 1.5 %,
  LZMA2 and zstd under 2 %, so compression would not have made a big download smaller anyway.
- **Update (later downloads of only the new posts)**: dropped by the owner. A download is one-off.
- **One `Downloader` download per post**: no durability, and thousands of task rows. Rejected.
- **Calling gallery-dl**: an external dependency, credentials handed to another tool, and no
  blacklist, safe mode or library reuse. Rejected.
- **Downloading in the view's sort order**: only id order can walk past 20,000 posts, and order
  means nothing in a folder. Rejected.

## Risks and open questions

1. **Rate limits.** One media request at a time is the safe start; does Gelbooru tolerate two in
   parallel for authenticated users **(verify)**?
2. **Folder choice on macOS.** The app is not sandboxed today, so a plain path works. If it ever is,
   the destination needs a security-scoped bookmark to resume after a restart.
3. Should **favorites lists** (`fav:<user>`), pools and other source kinds be downloadable the same
   way? They fit the descriptor, but `fav:` sees only about 25k posts.

## Built

The design above shipped with these changes and findings:

- **Posts already in the library on import.** Importing a download folder adds a post that is
  already saved (same source and id, or the same file saved from another booru) to the chosen favorites or
  album as the item it is, and counts it as `already in your library`. When both md5s are known and
  differ, the booru replaced the file: the folder's becomes a new item. Only new posts get the
  import's own metadata.
- **A manifest with a file name that leaves the folder** (`../x`, a slash) is refused as a whole:
  `This folder is not a Panbooru download`.
- **Retry skipped**: a post that is gone from Gelbooru stays skipped with `Deleted on Gelbooru`.
- **Pause all and Resume all** in the task popover also pause and resume search downloads.
- **Finished cards** stay until dismissed; a download that was already done when the app started
  gets no toast.
- **The sheet**: shows no post count or size estimate. The
  name preview guesses the extension from the post's media type, because Explore posts carry no
  file URL; the download itself uses the file's real extension. `Download all…` in the sidebar has
  no loaded posts to preview, so it shows no example names.
- **Name collisions**: a post whose transfer fails gives its name back, so the next attempt uses
  the same name rather than ` (2)`.
- **(verify) items.** The id walk's terms next to `{a ~ b}` groups and a query's own `id:` terms
  are covered by unit tests of the query text (`batchTagsKeepsGroupsAndUserIdTerms`); how
  Gelbooru answers them was not checked against the live site.
- **Three files at a time**, like original downloads: small files spend most of their time on
  the round trip. A rate-limited file waits and tries again; the others carry on. Pause lets the
  files in flight finish.
- **Fresh connections every 16 MB.** Gelbooru's image hosts serve a connection at several MB/s
  for its first 20 to 40 MB and at about 0.6 MB/s after that, so a long download on one kept-alive
  connection crawled. The fetcher moves media to a new connection after 16 MB (all media, not
  just downloads).
