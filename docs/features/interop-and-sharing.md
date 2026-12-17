# Interop and sharing

Two sheets cover everything. **Export** takes an album or a selection and writes it in one of four
formats: named files with tag sidecars, a CBZ, an offline web gallery, or a Panbooru share. **Import**
reads a Panbooru link, file or package, a running Hydrus client, an Eagle library, or a folder that
gallery-dl or a similar tool wrote. Album sharing between Panbooru users comes in two forms. A **link** is
small and the recipient re-fetches the images from Gelbooru; it is the default. A **package** carries the
originals.
Both open in the same preview sheet, and the work runs in the existing task bar.

Research input: [research/interop.md](research/interop.md). Formats, field mappings and prior art
come from there and are not repeated here. Facts marked **(verify)** there stay unverified.

## What the owner asked for

- Export albums as CBZ or a static HTML gallery, with file names built from tags, and metadata
  sidecars that Hydrus, Eagle or digiKam can read.
- The reverse: importers for Hydrus and Eagle libraries.
- Album sharing between Panbooru users, with two options to compare: (a) a light share (post ids,
  metadata and cover settings in a small file or a `panbooru://` code; the recipient re-fetches media)
  and (b) a full package (originals plus metadata in one archive).

## Design

### Entry points

| Where | Control | Opens |
| --- | --- | --- |
| Album page header | `Export…` quiet button between the safe-mode shield and `Delete album` | Export, scope = album |
| Album card context menu (Albums page) | `Export…` after `Edit cover` | Export, scope = album |
| Selection bar (Explore, Favorites, album) | `Export…` icon button after `Download originals`, `Mod+E` | Export, scope = selection |
| Albums page tool row | `Import…` quiet button before `Create album` | Import |
| Opening a `.panbooru` file (Finder, drag onto the window) or a `panbooru://` link | — | Preview sheet directly |

The selection bar keeps its one-click `Download originals` ZIP. Export is the version with options.
Icons: the mockups use `external` for Export and `download` for Import. Phase 1 adds a Lucide `share`
icon to `src/app/icons/` for Export.

### Export sheet

![Export sheet over an album, Files format: tag-colored template, live preview, tag files, destination](img/interop-and-sharing-export-files.png)

One `PbDialog` (660 px wide). The title is `Export “<album>”` or `Export 37 posts`, followed by a faint
count. Under it is a **format picker**: four equal segments (`Files`, `CBZ`, `Web gallery`, `Panbooru`)
in a field-colored track, with the active segment in `Theme.popupActive`. A faint line under the picker
says what the format is for. Below that, each format shows its own rows (label column 112 px, controls on
the right). The footer always shows the **estimate** at the left (count and size, then a faint line for
what is skipped) and `Cancel` and the primary action at the right. The sheet remembers the last format
and its options per workspace.

**Files** (the default):

- **File names**: a template field. Tokens are colored like tags in the search field: the token name
  takes its category color (`{artist}` red, `{character}` green, `{copyright}` pink, `{meta}` yellow,
  `{general}` blue), and non-tag tokens (`{id} {md5} {sha256} {ext} {rating} {score} {width}
  {height} {album} {index}`) are muted. Braces and options are faint. Options follow the research
  recommendation: `:n=2` (first N tags), `:sep=+`, `:max=40`. The `+` button at the end opens a token
  popover (token, one-line meaning, a click inserts it). Default: `{artist:n=2} - {id}.{ext}`.
- **Live preview**: the first three posts in album order, rendered with the same category colors, with
  each file's size at the right. It updates on every keystroke; the backend function is pure and fast.
  Under the preview, one quiet line: a green check and `All 125 names are unique`. If names collide,
  it reads `4 names repeat; “ (2)” is added` in `Theme.yellow`. If the template has neither `{id}`
  nor `{md5}`, Export is still allowed but the line says so. An empty token drops the separator that
  follows it (`kantoku - 10377120.mp4`, not `kantoku -  - 10377120.mp4`).
- **Tag files**: `XMP` (digiKam, darktable, Lightroom), `JSON` (gallery-dl and Danbooru fields,
  re-importable), `Text` (one tag per line with namespaces, for Hydrus). Each is a checkbox with a
  faint hint. XMP and JSON are on by default. Sidecars are named `<file>.<ext>.xmp|json|txt`.
- **Save as**: `Folder` or `ZIP file`, the destination path (middle-elided) and `Change…`. The
  default destination is the Downloads folder (Settings › Downloads), in a folder named after the
  album.

![Close-up: CBZ and Web gallery options](img/interop-and-sharing-export-formats.png)

**CBZ**: album order with the cover first, pages zero-padded. **Videos**: `Use a still frame`
(default) or `Leave out`, with a faint count. **Metadata**: `ComicInfo.xml` and `Panbooru data`
(a `panbooru.json` with every post's tags and ids, so the CBZ imports back). Both are on. The output is
one `<album>.cbz`.

**Web gallery**: a folder (ZIP optional, under the same Save as row) with `index.html`, `data.js`,
`thumbs/` and `large/`. **Images**: `Large, 2048 px` (default) or `Originals`. **Show**: `Tags`
(click to filter) on, `Post links` (a Gelbooru post page link per image) off. The faint line says
it opens offline and nothing loads from the internet.

**Panbooru** (sharing). With this format selected, the title changes to `Share “<album>”`:

![Export sheet, Panbooru format: Link (default) or Package](img/interop-and-sharing-share.png)

- Two choice cards. **Link** (selected by default; the faint size is about 1 KB): post ids, order and
  cover. **Package** (the size of the originals): originals and tags in one file.
- **Link** shows the `panbooru://album/1#…` code in a read-only monospace box (two lines, elided),
  `Copy link` (primary) and `Save .panbooru file…`. The faint note says the file also carries tags and
  a cover preview. When the code is longer than 2,000 characters (about 350 posts), a quiet line
  under the box says `Long for chat apps; a file is safer`. Copying is still allowed.
- **Package** replaces the code box with the destination row. The footer button becomes
  `Save package…`.
- The footer start always reads `Only public post ids and tags. No account, key or file paths.`

**Running and finishing.** Export closes the sheet at once and adds an export task to the task bar
(`Exporting Wallpapers · 40 of 125`, determinate by bytes, with Cancel). When it finishes, a toast
says `Exported to Downloads` with a `Show` action that reveals the file or folder. Failures stay in the
task popover as a failed card (red bar priority, per UI decisions section 13): `Disk full`, `Folder
can't be written to`, or `3 originals were missing and were skipped`, the last as a note, not a
failure. Cancel deletes the partial output: files are written as `.part` and renamed, and a partial
folder is removed.

### Receiving a share

![Opening a .panbooru file: preview sheet with cover fan, counts and destination](img/interop-and-sharing-receive.png)

The **preview sheet** (600 px) opens over whatever is on screen when a `.panbooru` file or package is
opened, a `panbooru://` link arrives, or `Continue` is pressed in Import › Panbooru.

- Title `Shared album`; the faint subtitle is the file name or `From a Panbooru link`.
- The album's fan cover on the left (the real `AlbumFan` geometry; the sender's cover choice and crop
  settings) and the album name (22 px) on the right. Under the name, one line of the album's top tags
  in category colors: up to three artists, then characters, then copyright.
- Three stat lines, each with an icon: `128 posts` with a faint `in the sender's order, with their
  cover`; a green check with `41 already in your library` (matched by source and id, then md5, then
  sha256 for packages); a download icon with `87 to download from Gelbooru` and a faint size estimate.
  For a package that line reads `87 originals in the package`. A fourth line appears only when it
  applies: `12 aren't shown in a safe workspace and are skipped`.
- **Add to**: `New album` (default) or any existing album (merge: posts are appended in the shared
  order, nothing is reordered or removed), plus a name field. If the name is taken, the field is
  prefilled as `Wallpapers (2)` and a faint line says `“Wallpapers” already exists. Choose it in the
  list to merge into it.`
- Footer: faint `Downloads run in the background.`, then `Cancel` and `Add album` (or `Add to album`
  when merging).

**A link without tags.** A link carries only ids. The sheet opens at once with the counts, which are
computed locally. The fan and the tag line fill in after one Gelbooru lookup of the four cover posts.
Until then the fan shows the empty placeholder and a `Spinner`. With no credentials, or when Gelbooru
is unreachable, the tag line is left out and a faint line says `Images download when Gelbooru is
reachable.` `Add album` stays enabled.

**Errors** are shown inline in the sheet, never in a second modal:

- `This link is damaged or cut off.` (checksum)
- `Made by a newer Panbooru. Update to open it.` (unknown major version)
- `This package is damaged: 2 files don't match.` (sha256). Add stays possible for the rest.
- `Not a Panbooru file.`

![After Add album: the album fills as posts arrive; progress in the task bar](img/interop-and-sharing-receive-progress.png)

After `Add album`, the album exists immediately: name, order and cover are written in one
transaction, so the sidebar and the Albums grid show it at once. Posts arrive through a **collection
import** with a new source kind, so the task strip, pause, resume, cancel and "Pause all" all work as
they do today. The card reads `Adding shared album`, then `Wallpapers (2) · 64 of 128 added`, with a
note for posts already in the library and for posts deleted on Gelbooru, which are skipped and listed
in a note rather than failing the task. The album card's subtitle reads `64 of 128 added` until the
import is done. Originals then download through the normal download queue, with the user's own
credentials, rate limit and safe mode.

### Import sheet

![Import sheet: Hydrus via the Client API, with namespace → category mapping preview](img/interop-and-sharing-import-hydrus.png)

One `PbDialog` (860 px). The left column lists the sources as two-line rows (name plus a faint
one-line description), with the active row in `Theme.popupActive`. The right side holds the selected
source's options. The footer shows an estimate and `Import <count>`.

- **Panbooru**: a paste field (validated live, e.g. `Album link · 128 posts`), a drop zone for a
  `.panbooru` file or package, and `Choose file…`. `Continue` opens the preview sheet above.
- **Hydrus**: the Client API address (default `127.0.0.1:45869`) and access key (masked; kept in
  the keychain via `SecretStore`). Connection status is shown inline in green (`Connected`) or red
  (`Hydrus didn't answer at that address`, `The key was refused`). A Hydrus search field
  (`system:archive creator:kantoku`) shows its live file count. **Tags** shows the mapping preview:
  each namespace found in the result, an arrow, the Panbooru category (with a colored dot and
  label), and the faint number of tags. Known namespaces are fixed: `creator:` → Artist,
  `character:` → Character, `series:` → Copyright, `meta:` → Metadata, no namespace → General, and
  `rating:` → the post rating. Any other namespace gets a combo box (General by default, or any
  category, or `Leave out`). **Add to** works as in the preview sheet; the default is a new album
  named `From Hydrus`. `Find Gelbooru posts by md5` (on) links files to real Gelbooru posts, which
  brings ids and authoritative categories.
- **Eagle**: a `.library` folder path with `Change…`. **Folders become albums** is a checklist
  (nested folders as `Parent / Child`), with counts. A faint note explains the limits.
- **Folder**: a folder path, with detection shown as a faint line (`gallery-dl JSON sidecars found
  for 412 of 420 files`). It also accepts Hydrus `.txt` and XMP sidecars and CBZs exported by
  Panbooru. The tag mapping preview is the same as for Hydrus when the sidecars have namespaces.

![Close-up: Import › Panbooru (paste or drop) and Import › Eagle (folders become albums)](img/interop-and-sharing-import-sources.png)

Imports run as collection imports in the task bar (`Importing from Hydrus · 312 of 1,284`). Duplicates
by sha256 are linked, not copied. Files with an md5 that Gelbooru knows become normal Gelbooru posts.
The rest become **local posts**: no source id, tags as mapped, original stored. A failure on one file
is listed in the task card's note (`3 files Hydrus could not send`) and does not stop the import.

## Behavior and rules

**Formats written**

| Output | Content |
| --- | --- |
| Link | `panbooru://album/1#<base64url>`: deflate of a binary record with version byte, source (`gelbooru`), name (UTF-8, ≤ 80 bytes), cover post index plus crop (focus x/y and zoom, 3 bytes), ordered ids as delta varints, and a CRC32. No md5, which keeps it short (research §8 table). |
| `.panbooru` file | ZIP: `manifest.json` (`format: "panbooru-share-1"`: album name, description, order, cover settings, and per post `source, id, md5, rating, tags{category:[…]}, width, height`) and `cover.jpg` (≤ 64 KB, the fan's front image). |
| Package | Same extension `.panbooru`, `format: "panbooru-album-1"`: the share manifest plus `sha256`, `size`, `mime` and `file` per post, and `files/<sha256>` (stored). The importer also keeps reading `panbooru-archive-1`. One extension and one "Open" for both; the manifest decides. |
| Files / sidecars | As recommended in research §3 and §4: XMP with `digiKam:TagsList`, `lr:hierarchicalSubject` and `dc:subject`; gallery-dl-shaped JSON with a `panbooru` object; Hydrus `.txt` with namespaces. |
| CBZ | Research §1: `ComicInfo.xml` and `panbooru.json` at the root. |
| Web gallery | Research §2: inline data in `data.js`, escaped; no network. |

**What may leave the library**

- Allowed: post id, md5, sha256, tags by category, rating, score, dimensions, mime, the album name and
  description, cover settings, the post's **source URL** (artist page, public upstream metadata; sidecars
  and JSON only), and the **Gelbooru post page URL** built from the id
  (`https://gelbooru.com/index.php?page=post&s=view&id=N`). That page is public and is built, never
  read from storage.
- Never: API key, user id, anything from `SecretStore`, stored `file_url` or sample URLs, request
  URLs or headers, local paths, workspace names, saved-at timestamps, favorite flags, membership in
  other albums, saved searches. Shares and packages are album-scoped and say nothing else about the
  sender's library.
- Every format reads only from a whitelist of fields (one `ExportRecord` struct), never from the raw
  snapshot JSON. That raw JSON may hold upstream URLs.

**Safe mode.** Export follows `ExportService` today: the selection is resolved in the current
workspace's mode, and an album not marked "Show in safe mode" cannot be exported from a safe
workspace. Receiving in a safe workspace skips non-General posts (counted in the preview). A new album
follows the same rule as `Create album` in that workspace.

**Limits.** No 500-file or 2 GiB cap for exports: they stream to disk. Before starting, a free-space
check refuses with `Not enough space: needs 31 GB`. ZIP outputs over 4 GiB, or with more than
65,535 entries, use ZIP64. Share links have no cap, but the 2,000-character note applies. Imports
batch in pages of 20 like other collection imports.

**Dedupe on receive and import:** (source, id), then md5, then sha256. Matching posts are linked, not
duplicated, and existing tags are not overwritten. The local snapshot wins (spec 7.2: no silent
refresh).

**Undo.** Adding a shared album is an import, so Cancel keeps what was added (spec 7.1). Deleting the
new album uses the existing album undo.

## Architecture fit

- **Pure logic (`src/core/`)**: `filenametemplate.{h,cpp}` covers parse, render to name and render to
  colored spans for the preview, plus the research §3 safe-name rules (NFC, reserved names, byte
  budget, case-folded dedupe). `sharecode.{h,cpp}` encodes and decodes links. Both are native (not
  ported), with Qt Test tables in `tests/tst_filenametemplate.cpp` and `tests/tst_sharecode.cpp`.
- **Backend (`src/backend/jobs/`)**:
  - `ExportService` gains `format: files|cbz|web|share|package` and keeps `zip|archive` for the
    current callers. Format writers live in `exportformats/` (`sidecars.cpp`, `cbz.cpp`, `webgallery.cpp`,
    `share.cpp`). The selection is gathered on `DbThread` into `ExportRecord`s. Writing runs on the
    thread pool, as `run` does today. Progress and cancel use the existing callbacks, and the job is
    reported to the task bar as an export task.
  - `ZipWriter` gains ZIP64 (local and central extra fields, a ZIP64 end record) and a streaming read
    path in `ZipReader`, so large package entries are not loaded into memory (research §8b).
  - Receiving: `archiveimport.cpp` handles the `panbooru-album-1` and `panbooru-share-1` manifests. A
    new collection-import source kind `id-list` (ids stored in the import row, cursor as today) and
    `local-files` (Hydrus, Eagle, folder: a staged list in a new `import_staging` table) reuse
    `CollectionImportService`'s page and transaction model, so pause, resume and crash recovery come
    for free.
  - Interop readers: `src/backend/interop/hydrusclient.cpp` (Client API, read-only calls only),
    `eaglelibrary.cpp` (reads JSON files from disk), `foldersidecars.cpp` (gallery-dl JSON, `.txt`,
    XMP). Hydrus traffic goes through `SafeFetcher`, with a destination-policy exception for exactly
    the configured loopback host and port, only while an import from it is active. The access key is
    stored in `SecretStore` (`hydrus-client-api`) and never logged.
- **App (`src/app/`)**: `ExportController` and `ImportController` (taking `BackendClient`, no
  singletons). QML: `collections/ExportSheet.qml`, `shell/ImportSheet.qml` and
  `shell/SharePreview.qml`. The template field is a `TextEdit` with a `QSyntaxHighlighter`-style
  colorizer fed by the core span function. QML never sees paths beyond the display string, or any
  upstream URL.
- **Platform**: `panbooru` URL scheme and `.panbooru` document type (macOS `Info.plist`
  `CFBundleURLTypes` and `CFBundleDocumentTypes`/UTI; Linux `.desktop` `MimeType`; Windows registry
  at install). `QFileOpenEvent` is handled in `main.cpp` and forwarded to `ImportController`. A second
  launch with a link hands it to the running instance through the existing lock-file path.
- **Invariants**: SQL only on `DbThread`; the GUI never blocks (the preview's local counts run as one
  read; the Gelbooru cover lookup is async); all network goes through `SafeFetcher`; no secrets in
  exports or logs.

Files touched (implementation): `src/core/filenametemplate.*`, `src/core/sharecode.*`,
`src/backend/jobs/exportservice.*`, `src/backend/jobs/exportformats/*`, `src/backend/jobs/zipwriter.*`,
`src/backend/jobs/archiveimport*`, `src/backend/jobs/collectionimport*`, `src/backend/interop/*`,
`src/backend/net/safefetcher.*` (policy exception), `src/store/` (migration for `import_staging`,
`id-list` columns), `src/app/exportcontroller.*`, `src/app/importcontroller.*`, the QML listed above,
`pages/AlbumsPage.qml`, `collections/CollectionView.qml`, `explore/SearchRow.qml`,
`src/app/icons/share.svg`, the platform bundle files, and `tests/`.

## Light share vs full package

| | Link / `.panbooru` file (light) | Package (full) |
| --- | --- | --- |
| Size, 128 posts | ~1 KB link; ~40 KB file | ~400 MB |
| Fits in | Chat message, QR (≤ ~350 posts), mail | File transfer, drive, USB |
| Recipient needs | Gelbooru reachable and credentials set | Nothing |
| Survives upstream deletion | No (deleted posts are skipped and listed) | Yes |
| Redistributes artwork | No, only references | Yes: the user is sending files |
| Preview before adding | Counts at once; tags and cover after a 4-post lookup (link) or at once (file) | Everything at once |
| Effort | Low | Low to medium (+ ZIP64) |

**Recommendation: both, with Link as the default.** It covers how albums are normally passed around
(like booru pools), costs nothing to send, and respects the source. Package is the escape hatch for
deleted posts and offline use. It reuses the archive path that already exists and shares the preview
sheet, so the second option costs little.

## Alternatives considered

- **Separate dialogs per format or per app** (a Share dialog, a CBZ dialog, a Hydrus dialog): rejected.
  It means more entry points and the same rows (destination, estimate) repeated. Format and source are
  one picker each.
- **Grabber-style `%token%` or gallery-dl `{a!c:spec}` syntax**: braces with simple `:key=value`
  options read better and match gallery-dl closely enough for people who know it (research §3).
- **md5 inside the link**: it makes links about 4 times longer. md5 lives in the `.panbooru` file,
  and links rely on (source, id).
- **Hydrus direct DB read**: fragile across Hydrus versions (research §5). The Client API only.
- **Pushing to Hydrus or Eagle through their APIs on export**: deferred. Sidecars and folder import
  cover it without holding credentials for other apps.
- **Embedding XMP into exported images**: needs Exiv2 and changes the bytes. Sidecars only.
- **A server or relay for sharing**: out of scope; there is no server, by design.

## Risks and open questions

1. **Local posts.** Hydrus, Eagle and folder imports produce files with no Gelbooru id. The library
   model assumes a source post. Allow a `local` source (no refresh, no upstream link)? Or import only
   md5-matched files and list the rest? The recommendation is a `local` source, but it touches the
   schema and the viewer details panel.
2. Should the receive sheet apply the **tag blacklist** (a separate feature) by skipping blacklisted
   posts with a count line? This needs alignment with that feature.
3. **Gelbooru id lookups** for a link: confirm a batched lookup (an OR of `id:` terms) or accept one
   request per page of 20 **(verify)**.
4. Hydrus md5 access (`/get_files/file_hashes` or a metadata field) and `system:hash` syntax
   **(verify)**. Eagle's on-disk layout is reverse-engineered **(verify against a real library)**.
5. Should the share mark the sender's rating mix so a receiver in a safe workspace knows that most
   of the album will be skipped? The current design counts it in the preview only.
6. Windows URL-scheme registration needs an installer. Until there is one, pasting into Import ›
   Panbooru is the path.
7. Do Komga and Kavita tolerate a non-image `panbooru.json` inside a CBZ **(verify)**? If not, make
   it opt-in.

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Files export | Template, safe names, XMP/JSON/txt sidecars, export task, ZIP64, the Export sheet with only Files enabled (sidecars and embedding exist from search downloads) | M | Light feel | None |
| 2. Light share | Link and `.panbooru` file, preview sheet, `id-list` import kind, Import sheet with the Panbooru source, URL scheme and file association on macOS and Linux | L | Q3, Q5, Q6; light feel | `platform`, `live` (Q3) |
| 3. Package | `panbooru-album-1` write and read, streaming `ZipReader` | M | None | None |
| 4a. CBZ | CBZ export | S | Q7 | `live` (Komga, Kavita) |
| 4b. Web gallery | Offline web gallery, escaping tests, three browsers | M | Light feel | None |
| 5a. Folder import | gallery-dl and similar folders with sidecars, after the local-post decision | M | Q1, Q2 | `migration` (local posts) |
| 5b. Hydrus | Hydrus Client API import | M | Q4 | `network`, `live` |
| 5c. Eagle | Eagle `.library` import | S | None | None |
