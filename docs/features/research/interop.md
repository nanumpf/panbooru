# Interop research: export, import, album sharing

Status: research (December 2026). Nothing here is decided. Facts marked **(verify)** came from secondary
sources or memory and should be checked against the real tool before building on them.

Panbooru data model used for the mapping tables below:

| Panbooru field | Notes |
| --- | --- |
| post id (source-scoped, e.g. Gelbooru id) | integer, ~8 digits today |
| tags by category | artist, character, copyright, general, meta |
| rating | general / sensitive / questionable / explicit (booru rating) |
| score | integer, upstream |
| source URL | the artist's page, free text |
| md5 | upstream md5 (also the upstream file name) |
| width, height, mime | |
| original on disk | content-addressed by sha256 |
| favorites, albums (ordered, cover post + cover crop settings), saved searches | |

What already exists in the code base and matters for effort estimates:

- `src/backend/jobs/zipwriter.{h,cpp}`: stored entries for files, deflated entries from memory, UTF-8
  name flag, **no ZIP64** (archive and entries < 4 GiB).
- `ZipReader` / `archiveimportzip.cpp`: reads stored and deflated entries, **understands ZIP64**.
- `ExportService`: plain ZIP of originals, or `panbooru-archive-1` (`manifest.json` + `files/<sha256>`),
  limits 500 files / 2 GiB, safe-mode aware.
- `archiveimport.cpp`: imports `panbooru-archive-1`, verifies sha256, dedupes by sha256.
- JPEG thumbnail generation (QImage) exists.

Effort scale: **low** = days, pure Qt, no new dependency; **med** = a week or so, or a protocol client;
**high** = a new third-party dependency, an undocumented format, or a moving target.

---

## 1. CBZ + ComicInfo.xml

### Container

A CBZ is a plain ZIP of images. There is no formal spec; the de facto rules every reader follows:

- Pages are the image entries, **sorted by file name** (readers differ on natural vs lexical sort, so
  zero-pad: `0001.jpg`, `0002.png`, ... and avoid sub-folders).
- The **cover is the first page** in sort order in practically every reader (Komga generates its
  default artwork "from the book's first page"). Do not rely on the `FrontCover` page type alone:
  put the album cover first.
- Images should be stored (not deflated); JPEG/PNG/WebP/GIF are widely supported, AVIF/JXL less so.
  Video is not supported by any of the readers below.
- `ComicInfo.xml` sits at the **archive root**, named exactly that (Kavita's docs state both rules).

### ComicInfo schema

Spec: Anansi Project, <https://anansi-project.github.io/docs/comicinfo/intro>. v2.0 is the stable
schema; v2.1 is a draft (<https://anansi-project.github.io/docs/comicinfo/schemas/v2.1>,
repo <https://github.com/anansi-project/comicinfo>, drafts under `drafts/v2.1`). Readers accept both;
emitting v2.0 elements plus the few v2.1 additions (`Tags`, `GTIN`, `StoryArcNumber`,
`Translator` **(verify which of these are v2.1-only)**) is harmless because every element is optional.

All elements (v2.1, all optional, schema order matters for strict validators):
`Title, Series, Number, Count, Volume, AlternateSeries, AlternateNumber, AlternateCount, Summary,
Notes, Year, Month, Day, Writer, Penciller, Inker, Colorist, Letterer, CoverArtist, Editor,
Translator, Publisher, Imprint, Genre, Tags, Web, PageCount, LanguageISO, Format, BlackAndWhite,
Manga, Characters, Teams, Locations, ScanInformation, StoryArc, StoryArcNumber, SeriesGroup,
AgeRating, Pages, CommunityRating, MainCharacterOrTeam, Review, GTIN`.

- Comma-separated lists: creator fields, `Genre`, `Tags`, `Characters`, `Teams`, `Locations`,
  `StoryArc`, `StoryArcNumber`, `SeriesGroup`. `Web` holds **space-separated** URLs (spaces inside
  a URL percent-encoded). Doc: <https://anansi-project.github.io/docs/comicinfo/documentation>.
- `AgeRating` enum: `Unknown, Adults Only 18+, Early Childhood, Everyone, Everyone 10+, G,
  Kids to Adults, M, MA15+, Mature 17+, PG, R18+, Rating Pending, Teen, X18+`.
- `Manga`: `Unknown, No, Yes, YesAndRightToLeft`. `CommunityRating`: decimal 0–5, one fraction digit.
- `Pages/Page` attributes: `Image` (int, required; page index, 0-based in ComicRack practice
  **(verify)**), `Type` (space-separated list of `FrontCover InnerCover Roundup Story Advertisement
  Editorial Letters Preview BackCover Other Deleted`), `DoublePage`, `ImageSize`, `Key`, `Bookmark`,
  `ImageWidth`, `ImageHeight`. `Pages` annotates pages; it does **not** reorder them.

### What readers honor

| Reader | Notes |
| --- | --- |
| Komga | Reads Title, Summary, Number, Year/Month/Day, all creator roles (comma split), Web (links), Tags (comma split), GTIN, Series/Volume, AgeRating, Publisher, Manga=YesAndRightToLeft (RTL), Genre, LanguageISO, Count, SeriesGroup (collections), StoryArc/AlternateSeries (read lists). <https://komga.org/docs/guides/scan-analysis-refresh/> |
| Kavita | ComicInfo at root, supports the v2.1 draft; maps Title, creators, Genre, Tags, LocalizedSeries, SeriesSort. <https://wiki.kavitareader.com/guides/metadata/comics/> |
| Mihon / Tachiyomi (local source) | `local/<series>/<chapter>.cbz` or folders; `cover.jpg` in the series folder; folders inside archives ignored. Reads `ComicInfo.xml` for title/number/scanlator and migrated the old `details.json` to ComicInfo **(verify; only fork commits and aggregators found)**. <https://mihon.app/docs/guides/local-source/> |
| YACReader | Reads ComicInfo.xml on import in recent versions (title, number, creators, summary) **(verify)**. |

### Mapping

| ComicInfo | Panbooru |
| --- | --- |
| `Title`, `Series` | album name |
| `Summary` | album description |
| `Penciller` (or `Writer`) | union of `artist` tags, humanized (`some_artist` → `some artist`) |
| `Characters` | union of `character` tags |
| `Genre` / `SeriesGroup` | `copyright` tags (franchise) |
| `Tags` | optional: most frequent general tags (cap ~30, comma lists get long) |
| `Web` | post page URLs are too many; use the album's first-post page or omit |
| `AgeRating` | max rating: general → `Everyone`, sensitive → `Teen`, questionable → `Mature 17+`, explicit → `Adults Only 18+` |
| `PageCount`, `Pages` | count, `FrontCover` on page 0 (cover moved first), `ImageWidth/Height/Size` |
| `Notes` | "Exported by Panbooru <version> on <date>" |
| `Year/Month/Day` | export date or album creation date |

**Lost:** per-page tags, scores, sources, md5, rating per post, cover crop settings, videos (must be
skipped or replaced by their poster frame). Mitigation: add a `panbooru.json` sidecar inside the CBZ
(readers ignore non-image entries **(verify for Komga, it lists unknown entries in some versions)**) so
a CBZ can round-trip back into Panbooru.

**Complexity: low.** ZipWriter already streams stored entries; ComicInfo is a small QXmlStreamWriter
document. Only gotchas: zero-padded naming, cover first, skip videos, warn > 4 GiB (no ZIP64).

---

## 2. Static HTML gallery

Goal: one folder (optionally zipped) that opens from `file://` in any browser with no network.

### Must-haves

- `index.html` with inline CSS/JS, no CDN, no web fonts. Data embedded as
  `<script>window.GALLERY = {...}</script>`; **`fetch()` of a JSON file fails on `file://` in
  Chromium**, so the data must be inline or in a `data.js` loaded via `<script src>`.
- `thumbs/` (grid), optional `large/` (screen-size), optional `originals/`. Relative paths only.
- Lightbox with keyboard (←/→/Esc), `loading="lazy"` on thumbs, `width`/`height` attributes to avoid
  layout shift, video via `<video controls preload="none" poster=...>`.
- Tag list per post and a client-side filter (tag click → filter grid). Tags must be escaped:
  render with `textContent`, and escape `</` inside the embedded JSON (`<\/`) — tag names are
  untrusted upstream text (XSS).
- No upstream URLs that load anything (QML invariant does not apply here, but an offline gallery
  should not phone home); source URLs as plain `<a rel="noreferrer">` links only.
- Safe mode filter applied at export time, same as `ExportService`.

### Sizing (prior art defaults)

| Tool | Thumbs | Display | Originals |
| --- | --- | --- | --- |
| sigal | 200×150 (`thumb_size`) | 640×480 (`img_size`), JPEG q85 progressive | `keep_orig=False` by default; `zip_gallery` optional. <https://sigal.readthedocs.io/en/latest/configuration.html> |
| thumbsup | 120 px square (`--thumb-size`), 300 px high "small" | 1000 px high "large" | `--photo-download=resize|copy|symlink|link`, default resize. <https://thumbsup.github.io/docs/3-configuration/output-settings> |

Suggested Panbooru defaults: thumbs 360 px long edge JPEG q80 (~20–40 KB), large 2048 px long edge
JPEG q85 (~300–600 KB) or "originals only" for small albums. Rough sizes for 100 posts: thumbs 2–4 MB,
large 30–60 MB, originals 100–300 MB (Gelbooru images average ~1–2 MB; videos far more).

Other prior art: PhotoPrism has no static export (album download is a ZIP of originals; sharing needs
the server). gallery-dl downloads only, it never generates galleries.

**Lost:** nothing important for viewing; not machine-importable unless `data.js` doubles as the
Panbooru light-share JSON (cheap and worth doing).

**Complexity: med.** QImage scaling and JPEG writing exist; the work is the template, escaping, a
lightbox in ~200 lines of vanilla JS, and testing in three browsers.

---

## 3. Filename templates

### Conventions

- **gallery-dl** format strings (<https://github.com/mikf/gallery-dl/blob/master/docs/formatting.md>):
  `{field!conv:spec}`. Useful specs: `J<sep>/` join (`{tags_artist:J, /}`), `[0:80]` slice,
  `[b0:80]` byte slice, `X<max>/<suffix>/` truncate with ellipsis, `L<max>/<repl>/` replace when too
  long, `?<pre>/<post>/` affixes when non-empty, `{a|b}` fallback. Booru default filename is
  `{category}_{id}_{md5}.{extension}` **(verify)**. Path sanitizing: `path-restrict` (`auto` →
  `unix` `/` or `windows` `\ | / < > : " ? *`, also `ascii`, `ascii+`), `path-replace` `_`,
  `path-remove` control chars, `path-strip` trailing `. ` on Windows.
  <https://gdl-org.github.io/docs/configuration.html>
- **Grabber (imgbrd-grabber)**: `%token%` with options after a colon: `%artist:separator=+,maxlength=40%`.
  Tokens: `%md5% %id% %ext% %artist% %copyright% %character% %general% %all% %rating% %score%
  %website% %date% %width% %height% %count% %num% %position%`, `%allo%` (unsanitized). Options:
  `maxlength`, `unsafe`, `separator`, `count`, `sort`, `case`, `includenamespace`,
  `excludenamespace`, `ignorenamespace`, `format`, `timezone`. Conditionals `<...>`, `<"tag">`,
  `<if?then:else>`. `javascript:` filenames. Settings also offer "multiple artists" handling
  (keep all / keep N / replace with a fixed word) **(verify name)**.
  <https://www.bionus.org/imgbrd-grabber/docs/filename.html>
- **Hydrus export**: pattern with `{hash}`, `{tags}`, `{nn tags}`, `[namespace]` (e.g. `[creator]`),
  `{file_id}` **(verify)**; default is the sha256.

Recommendation: a Grabber-style token syntax is easier for users than Python format strings. Support
`{id} {md5} {sha256} {ext} {artist} {character} {copyright} {general} {meta} {rating} {score}
{width} {height} {source} {album} {index}` with `:sep=`, `:max=`, `:n=` (first N tags) options and a
"multiple" fallback word. Default: `{artist:n=2:sep=+} - {id}.{ext}`; collision-safe defaults always
contain `{id}` or `{md5}`.

### Filesystem-safe rules (cross-platform; apply all of them on every OS since files move)

- Replace `< > : " / \ | ? *` and control chars 0x00–0x1F, 0x7F. Booru tags hit this often
  (`fate/grand_order`, `:3`, `?`, `*`, `\m/`). Replacement `_`, or Unicode look-alikes (gallery-dl's
  `windows+`) as an option.
- Strip trailing `.` and space per component; avoid leading `-` and `.`.
- Windows reserved base names (case-insensitive, also with any extension): `CON PRN AUX NUL
  COM1–COM9 LPT1–LPT9` (and the superscript-digit variants) → prefix with `_`.
- Length: 255 **bytes** per component on ext4/btrfs and 255 UTF-16 units on NTFS/APFS; Windows
  `MAX_PATH` 260 total unless long paths are enabled. Budget ~180 UTF-8 bytes for the stem, truncate
  on a code point boundary, truncate the **tag portion first**, never the id/md5/extension.
- Normalize to NFC (macOS hands back NFD from older HFS+ volumes; ZIP readers vary).
- Case-insensitive collisions on macOS/Windows: dedupe with ` (2)` using a casefolded set.

**Complexity: low** (pure function, unit-testable with vectors).

---

## 4. Sidecar metadata

### XMP

Key properties:

| Property | Meaning | Panbooru |
| --- | --- | --- |
| `dc:subject` (bag) | flat keywords | every tag, leaf name only (`foo`) |
| `lr:hierarchicalSubject` (bag), ns `http://ns.adobe.com/lightroom/1.0/` | `|`-separated paths | `artist|foo`, `character|bar`, `general|baz` |
| `digiKam:TagsList` (seq), ns `http://www.digikam.org/ns/1.0/` | `/`-separated paths | `artist/foo` |
| `MicrosoftPhoto:LastKeywordXMP` | `/`-separated, Windows Photo Gallery | optional |
| `mediapro:CatalogSets` | `|`-separated | optional, skip |
| `xmp:Rating` | 0–5 stars, -1 rejected | **no clean mapping**: booru rating is a content rating, score is unbounded. Leave unset, or map favorites to 5 as an option |
| `dc:source` | resource this was derived from | post page URL (or the artist source URL) |
| `dc:identifier` / `xmpMM:DocumentID` | identifiers | `md5:<hex>`, `gelbooru:<id>` |
| `dc:title`, `dc:description` | | album name / none |
| `dc:creator` (seq) | | artist tags |

Content rating is kept as a hierarchical tag `rating|explicit` (and `rating/explicit`), score as
`score|123` only if the user wants it.

**Hierarchy gotchas:** digiKam and `LastKeywordXMP` use `/`; `lr:hierarchicalSubject` and
`mediapro:CatalogSets` use `|` (KDE bug 435267, <https://bugs.kde.org/show_bug.cgi?id=435267>). Booru
tags containing `/` (`fate/grand_order`, `ac/dc`) would split into a false hierarchy in digiKam;
replace `/` inside the tag with `∕` (U+2215) or `_` for `TagsList` only. `|` in tags is rare but must
be replaced the same way for `hierarchicalSubject`. Put the category as the top level, optionally under
a root `Panbooru` so imports don't pollute an existing digiKam tag tree.

**What digiKam reads:** one source per priority list, first hit wins:
`Xmp.digiKam.TagsList` → `Xmp.lr.hierarchicalSubject` → `Xmp.dc.subject` → `Iptc.Application2.Keywords`
(configurable in Settings → Metadata → Advanced; "Read all metadata for tags" merges since 7.5).
digiKam writes all of `TagsList`, `hierarchicalSubject`, `LastKeywordXMP`, `CatalogSets`, `dc:subject`
(leaves only). So write **both** `digiKam:TagsList` and `lr:hierarchicalSubject` with identical content
plus `dc:subject` leaves. Sources: KDE bugs 402288, 481180;
<https://mail.kde.org/pipermail/digikam-users/2019-November/029741.html>;
<https://docs.digikam.org/en/setup_application/metadata_settings.html>.

**Sidecar naming:**

| App | Convention |
| --- | --- |
| digiKam | default `file.jpg.xmp`; option "Sidecar file names are compatible with commercial programs" → `file.xmp`. Modes: sidecar only / item + sidecar / sidecar for read-only items only; "Read from sidecar files" ignores embedded data. |
| darktable | `file.jpg.xmp`; duplicates `file_01.jpg.xmp`. Writes `dc:subject` and `lr:hierarchicalSubject` **(verify)**. Changes made by other apps after import are ignored unless the startup "look for updated XMP files" check is on. <https://docs.darktable.org/usermanual/4.8/en/overview/sidecar-files/sidecar/> |
| Lightroom Classic | `file.xmp` for raw only; for JPEG/PNG/TIFF it writes **into the file** and ignores sidecars **(verify for PNG)**. |
| exiftool, Hydrus | any name; Hydrus sidecars are configurable. |

Recommendation: write `file.ext.xmp` by default (digiKam/darktable default, unambiguous when
`foo.jpg` and `foo.png` coexist) with an option for `file.xmp`.

**Embedded vs sidecar:** embedding modifies the bytes, so the exported file no longer matches the
upstream md5 or Panbooru's sha256. Never embed into the stored original; embedding into exported
copies would need Exiv2 (heavy dependency, C++). Sidecars are plain XML via QXmlStreamWriter.

**Complexity: low** for sidecars, **high** for embedding (Exiv2, format coverage, video).

### JSON sidecars

- **gallery-dl** `--write-metadata` (postprocessor `metadata`, `mode: json`) writes `file.jpg.json`
  (extension appended to the full file name; `extension-format` replaces it instead, `filename`
  overrides). `--write-tags` writes a `tags` mode `.txt`. Booru JSON keys: `id, md5, tags` (space
  separated string), `rating, score, source, width, height, file_url, created_at`, plus
  `tags_artist, tags_character, tags_copyright, tags_general, tags_metadata` when the extractor's
  `tags` option is on; `category` (`gelbooru`), `filename`, `extension`, `search_tags`.
- **Danbooru post JSON** shape (`/posts/<id>.json`): `id, md5, file_ext, image_width, image_height,
  rating` (`g s q e`), `score, source, tag_string, tag_string_artist, tag_string_character,
  tag_string_copyright, tag_string_general, tag_string_meta, parent_id, created_at`. Pools:
  `{id, name, description, post_ids, category}`.
- **Hydrus** sidecars: `.txt` (one tag per line, default name `file.ext.txt`, optional
  `file.txt`) and `.json` (parsed with a user-defined parse formula, so any key layout works).
  <https://hydrusnetwork.github.io/hydrus/advanced_sidecars.html>

Recommendation: emit gallery-dl/Danbooru-shaped `file.ext.json` (the de facto lingua franca; a
TagStudio fork and many scripts already ingest gallery-dl JSON) with `tags_<category>` arrays and a
`panbooru` object for extras (sha256, album membership). **Complexity: low.**

---

## 5. Hydrus Network

### Importing into Hydrus

Namespace mapping used by Hydrus' own booru downloaders: artist → `creator:`, character →
`character:`, copyright → `series:`, meta → `meta:`, general → unnamespaced, rating → `rating:<value>`
tag **(verify rating)**. Underscores → spaces (Hydrus tags are space-separated words).

**Route A: folder + sidecars** (no API, works offline): export `file.ext` + `file.ext.txt` with
namespaced tags, plus `file.ext.urls.txt` for source/post URLs. The user drags the folder in or sets
up an Import Folder and configures the sidecar router once (tags → "my tags", URLs → known URLs).
Hydrus keeps no ratings, notes or timestamps from `.txt`; notes are supported, ratings/timestamps not
yet (per docs).

**Route B: Client API** (default port 45869, must be enabled; key header
`Hydrus-Client-API-Access-Key`; `GET /request_new_permissions?name=...&basic_permissions=[...]`
while the user has the "add from api request" dialog open).
<https://hydrusnetwork.github.io/hydrus/developer_api.html>

1. `GET /get_services` → find the local tag service (`my tags`, key `6c6f63616c2074616773` by
   default) and any rating services.
2. `POST /add_files/add_file` `{"path": "/abs/path"}` (same machine) or raw bytes
   (`application/octet-stream`) → `{status: 1 imported | 2 already | 3 previously deleted | 4 failed | 7 vetoed, hash}`.
3. `POST /add_tags/add_tags` `{"hash": ..., "service_keys_to_tags": {"<key>": [tags]}}`.
4. `POST /add_urls/associate_url` `{"hash": ..., "urls_to_add": [...]}`.
5. `POST /edit_ratings/set_rating` `{"hash", "rating_service_key", "rating"}` (like/dislike bool,
   numerical int, inc/dec int): could carry favorites → a like/dislike service.
6. `POST /add_notes/set_notes` for album name/description if wanted.

Albums have no Hydrus equivalent; use a tag like `panbooru album:<name>` (and
`panbooru album index:<n>` if order matters).

### Reading a Hydrus library (import into Panbooru)

**Client API (recommended).** `GET /get_files/search_files?tags=[...]&return_hashes=true` (no
implicit limit; `system:limit` to cap), `GET /get_files/file_metadata?hashes=[...]` (batch ~256)
→ `hash` (sha256), `size, mime, ext, width, height, duration, known_urls, ratings, notes`,
`tags[service_key].storage_tags / display_tags` keyed by status `"0"` current, `"1"` pending.
`GET /get_files/file?hash=` (Range supported), `GET /get_files/thumbnail?hash=`. Searching by md5:
`system:hash = <md5> md5` predicate **(verify syntax)**. Must go through `SafeFetcher` with a
localhost policy exception and the key stored via `SecretStore`.

**Direct read (fallback, read-only, client must be closed).** `db/` holds `client.db` (services,
`files_info` size/mime/width/height/duration, current-files tables), `client.master.db` (`hashes`,
`tags`/`namespaces`/`subtags`, `urls`), `client.mappings.db` (`current_mappings_<service_id>`),
`client.caches.db` **(verify table names; undocumented and they change between versions)**. Files:
`db/client_files/fXX/<sha256>.<ext>` and thumbnails `tXX/<sha256>.thumbnail`, XX = first two hex
chars (optional extra level `fXX/Y/` since ~v660). Migration doc:
<https://hydrusnetwork.github.io/hydrus/database_migration.html>. Mime is an internal enum and the
schema drifts weekly — this is the fragile route; the file layout alone (hash = sha256 = Panbooru's
content address) is stable and useful for dedupe.

Data mapping into Panbooru: sha256 matches directly; namespaced tags map back to categories; booru
post id/md5 are only recoverable from `known_urls` (`.../index.php?page=post&s=view&id=N`) or
`md5:`-like tags, so many Hydrus files become "local-only" posts with no source id.

**Complexity:** export via sidecars **low**; API export **med**; API import **med**; direct DB
import **high**.

---

## 6. Eagle (eagle.cool)

### Library on disk (reverse-engineered, **verify against a real library**)

```
Foo.library/
  metadata.json        # folders tree, smartFolders, quickAccess, tagsGroups, modificationTime, applicationVersion
  tags.json            # historyTags, starredTags
  mtime.json           # { itemId: mtime }
  images/
    <ITEMID>.info/
      metadata.json
      <name>.<ext>             # the original
      <name>_thumbnail.png     # optional preview
```

Item `metadata.json` (same fields as `GET /api/item/info`): `id, name, size, ext, tags[], folders[]`
(folder ids), `isDeleted, url, annotation, modificationTime, lastModified, width, height,
noThumbnail, palettes[{color:[r,g,b], ratio}]`, plus `btime, mtime` and `star` (0–5) when set.
Root folders: `{id, name, description, children[], modificationTime, tags, iconColor, ...}`.
Sources: <https://api.eagle.cool/item/info>, eagle-exporter
(<https://pypi.org/project/eagle-exporter/>), EaglePack Importer
(<https://www.obsidianstats.com/plugins/eaglepack-importer>).

### Eagle local API

Base `http://localhost:41595` (app must be running). Endpoints
(<https://api.eagle.cool/llms.txt>): `application/info`; `folder/create|rename|update|list|listRecent`;
`item/addFromURL(s)|addFromPath(s)|addBookmark|info|thumbnail|list|moveToTrash|refreshPalette|refreshThumbnail|update`;
`library/info|history|switch|icon`.
`POST /api/item/addFromPaths` `{"items":[{"path","name","website","tags","annotation"}], "folderId"}`.
The documented examples send no auth token; newer Eagle versions may require a `token` query parameter
**(verify)**.

### Mapping

| Eagle | Panbooru |
| --- | --- |
| folder (nested) | album (create one folder per album under a "Panbooru" parent) |
| tags (flat) | `artist:foo`, `character:bar`, plain general tags; or Eagle tag groups per category |
| `url` / `website` | post page URL (source URL into annotation) |
| `annotation` | source URL, score, rating |
| `star` | none (favorites → 5 optionally) |
| `name` | template file name |

Lost: album order (Eagle sorts by its own criteria), covers (Eagle folder covers are set by the user),
categories unless encoded in tag text or tag groups.

**Complexity:** export via API **low–med** (JSON over localhost through `SafeFetcher`); import from a
`.library` folder **med** (read JSON files, folders → albums, no booru ids except via `url`).

---

## 7. Other targets

- **Danbooru-style JSON** (see section 4): worth it as the generic "posts.json" export; zero
  dependencies, readable by scripts, by Hydrus' JSON sidecar parser and by gallery-dl-aware tools.
  **Low.**
- **Szurubooru** (self-hosted booru): `POST /posts/` multipart `content` + `metadata`
  `{tags, safety: safe|sketchy|unsafe, source, relations, notes, flags}`; tag categories via
  `POST /tag-categories`; auth `Authorization: Token base64(user:token)`; `POST /posts/reverse-search`
  returns `exactPost` for dedupe. <https://github.com/rr-/szurubooru/blob/master/doc/API.md>.
  Niche; tags need `PUT /tag/<name>` to set category. **Med.** Later, if asked.
- **TagStudio**: SQLite library in `.TagStudio/` inside the user's folder, tags with parent tags,
  fields; schema still moving (JSON → SQL migration in v9.5), and tag-package import is an open
  request (<https://github.com/TagStudioDev/TagStudio/issues/196>). Not worth a direct target yet;
  gallery-dl JSON sidecars are the realistic bridge. **High** for direct DB writes.
- **Booru-tag text files** (`file.txt`, comma separated, used by image-dataset tooling): trivial
  variant of the Hydrus `.txt` sidecar. **Low.**
- Pinterest and similar: no import format; skip.

---

## 8. Album sharing between Panbooru users

### (a) Light share: references, recipient re-fetches

Payload: format/version, source (`gelbooru`), album name, description, ordered post ids, cover post
id + crop/focus settings, optional md5 per post, optional per-post tags snapshot.

Size estimates (Gelbooru ids ~8 digits):

| Encoding | 100 posts | 1 000 posts |
| --- | --- | --- |
| ids, comma text | ~0.9 KB | ~9 KB |
| ids, delta varint + deflate + base64url | ~0.5 KB (~550 chars) | ~5 KB |
| + md5 (16 B raw each, incompressible) | +1.6 KB raw (~2.7 KB chars total) | +16 KB raw |
| JSON with full tags per post | ~150 KB raw, ~35 KB gzip | ~1.5 MB raw, ~350 KB gzip |
| JSON with id, md5, ext, w, h only | ~12 KB raw | ~120 KB raw |

Forms:
- **Text code / URL** `panbooru://album/import?v=1#<base64url>` (data in the fragment). Fits in
  chat messages and QR codes (QR binary max ~2.9 KB) up to roughly 200–300 posts without md5,
  ~80 with md5. Needs a URL scheme handler (Info.plist `CFBundleURLTypes` on macOS, `.desktop`
  `MimeType=x-scheme-handler/panbooru` on Linux, registry on Windows) and `QDesktopServices`
  / `QFileOpenEvent`. Also accept the same code pasted into a dialog, which avoids the OS handler.
- **File** `Album.panbooru-album` (deflated JSON, or a ZIP with `manifest.json` + `cover.jpg`
  thumbnail for a preview): any size, carries tags so the recipient sees metadata before fetching.

Recipient side: dedupe against the local library by (source, id) then md5; fetch the rest through
the normal download job (respects their API key, rate limits, safe mode); report posts deleted
upstream. md5 makes this robust (verify downloads, find a post again via `md5:<hash>` search if the
id changed or another source is used). Never include API keys, user ids or local paths (invariant).

Pros: tiny, no copyright redistribution of files, works across platforms. Cons: depends on upstream
availability and the recipient having the source configured; deleted posts are lost.

**Complexity: low** (file/code) + **low–med** (URL scheme registration per OS).

### (b) Full package: originals + metadata

Reuse `panbooru-archive-1` (already written and imported, sha256-verified) with an album-scoped
selection, or a sibling `panbooru-album-1` with a distinct extension (`.panbooru-album.zip`):

```
manifest.json   { "format": "panbooru-album-1", "createdWith": "...", "album": {...name, description,
                  order, cover: {post, crop}}, "items": [{source, id, md5, sha256, size, mime, w, h,
                  rating, score, sourceUrl, tags: {artist:[], ...}, file: "files/<sha256>"}] }
files/<sha256>  stored, no compression
thumb.jpg       optional preview for the import dialog
```

- **Size:** 100 posts ≈ 100–300 MB of images; 1 000 posts ≈ 1–3 GB; any video-heavy album exceeds
  4 GiB quickly → the writer needs **ZIP64** (reader already has it) or a split/limit. Current
  `ExportService` limits (500 files, 2 GiB) would need raising for this use.
- **Integrity:** ZIP CRC32 per entry plus sha256 per file in the manifest (already verified by the
  importer); a manifest-level `sha256` of the item list catches truncation of the manifest itself.
- **Signing (optional):** Ed25519 detached signature over `manifest.json` (`manifest.sig`) would let
  a recipient verify the sender, but Qt has no Ed25519 (needs libsodium/OpenSSL) and there is no key
  distribution story; skip for v1, reserve the file name.
- **Versioning:** `format` string with major version; importer rejects unknown majors, ignores
  unknown keys within a known major.
- **Dedupe on import:** sha256 against the store (no copy), else md5 + (source, id) to link to an
  existing post; album created new or merged, conflicts named `Album (2)`.
- **Safety:** reject `..`/absolute names (already `ZipWriter::safeName`), cap entry count/size,
  stream to disk rather than memory for large entries (`ZipReader::read` loads fully today).

**Complexity: low–med** given the existing archive path; ZIP64 writing adds **med**.

### Prior art

- **Eagle `.eaglepack`**: a ZIP with `pack.json` (`{images:[...]}`) and one `<ITEMID>.info/`
  folder per item (`metadata.json`, original, optional `_thumbnail.png`); Eagle's "export as pack"
  and its community resource packs use it. Essentially option (b). Source: EaglePack Importer docs
  above **(verify `pack.json` content beyond `images`)**.
- **Hydrus**: no album share; people share via export folders + sidecars, or via a shared tag
  repository (the PTR) where only hashes + tags travel and files are fetched separately — the same
  idea as option (a), keyed by sha256.
- **Danbooru pools / Gelbooru pools**: an ordered id list with a name and description — option (a)
  without the cover settings.

Recommendation: ship (a) as a file plus pasteable code first (cheap, small, matches how boorus
already share pools), and (b) by extending the existing archive format to album scope.

---

## Summary table

| Target | Direction | Maps cleanly | Lost | Effort |
| --- | --- | --- | --- | --- |
| CBZ + ComicInfo | export | album name/description, cover, order, artists, characters, age rating | per-post tags, sources, videos | low |
| Static HTML | export | everything for viewing | importability (unless data.js reused) | med |
| Filename templates | export | id, md5, categorized tags | — | low |
| XMP sidecar | export | categorized tags (hierarchical), source, md5 | score, content rating (as tag only), albums | low |
| gallery-dl / Danbooru JSON sidecar | export (+import) | all post metadata | album order (unless added) | low |
| Hydrus sidecar folder | export | tags (namespaced), URLs | albums, ratings | low |
| Hydrus Client API | export / import | tags, URLs, sha256, favorites via rating service | albums (tag hack), booru ids on import | med |
| Hydrus DB direct | import | everything | — but fragile | high |
| Eagle API | export | folders = albums, tags, url, annotation | order, covers, categories | low–med |
| Eagle .library | import | folders, tags, urls, files | booru ids, ratings | med |
| Szurubooru | export | tags with categories, safety, source | albums (pools exist, extra work) | med |
| Light share | share | album + order + cover settings | files (re-fetched) | low |
| Full album package | share | everything | — | low–med (+ZIP64 med) |

## Recommended priority

**Export targets**

1. Filename templates + safe-name function (underpins every other file export).
2. gallery-dl/Danbooru-shaped JSON sidecars and `.txt` tag sidecars (Hydrus-ready with namespaces).
3. XMP sidecars (`file.ext.xmp`, `digiKam:TagsList` + `lr:hierarchicalSubject` + `dc:subject`).
4. Album → CBZ with ComicInfo.xml (+ `panbooru.json` for round-trip).
5. Light album share (file + pasteable code), then full album package on `panbooru-archive-1`
   (+ ZIP64 writer).
6. Static HTML gallery.
7. Hydrus Client API push and Eagle API push (optional "send to running app").

**Import sources**

1. Panbooru album share / package (own formats, dedupe by sha256/md5/id).
2. Folders with gallery-dl JSON sidecars (most common booru-downloader output; recovers ids and
   categories).
3. Hydrus via Client API (sha256 dedupe, namespaced tags → categories).
4. Eagle `.library` folder (folders → albums).
5. XMP sidecars from digiKam/darktable (tags only), CBZ (pages → album).
6. Hydrus DB direct read only if users ask and the API route is impossible.
