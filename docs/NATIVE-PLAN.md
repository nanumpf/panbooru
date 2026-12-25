# Panbooru — native migration plan (no server, no HTTP)

Drafted 28 November 2026. Supersedes the server-facing parts of [`PORT-PLAN.md`](PORT-PLAN.md): D3, section 2 (API contract), 5.1 (cookies), 5.3 (video proxy).

**Goal:** one native executable that owns the library, talks to Gelbooru itself, and has no Node server, no HTTP between UI and backend, no accounts and no cookies. The SvelteKit app and server are retired once the user's existing library has been imported.

**Not a goal:** compatibility with the Node server's wire protocol or database file. The Node server keeps running until cutover; nothing here modifies it. A one-time importer (section 10) moves the data over.

Sources for this plan: the client in this repo, `docs/spec/`, and a read of the Node server (`panbooru/src/lib/server/`, about 10k lines) for **planning only**. Native code is written from the spec and the schema, not translated line by line. See section 13 for the AGENTS.md change this needs.

---

## 1. Decisions

| # | Decision | Choice | Why |
|---|---|---|---|
| N1 | Backend placement | In-process C++ library, called directly by the UI layer. No loopback HTTP (one exception: video streaming, N6). | Removes serialization, cookies, polling latency and the stream proxy. |
| N2 | Storage | SQLite (Qt Sql or sqlite3) in the app data dir, WAL mode. Schema derived from the current one (section 4), minus auth. | Same shape means the importer is a table copy and the domain model is already proven. |
| N3 | Authentication | None. The OS user account is the boundary. | Single local user. Deletes login, setup, sessions, rate limiting, argon2, `Origin` rules. |
| N4 | Gelbooru credentials | OS keychain (Keychain on macOS, libsecret on Linux), via QtKeychain or a thin wrapper. Fallback: `0600` file. A value the keychain refuses goes there too and is used until the keychain takes one again. | Replaces the AES-GCM key file. Never logged. |
| N5 | Media identity | Posts are addressed by `(source, remoteId)` / item id. No sealed "media ref" tokens. | The refs existed so the browser never saw upstream URLs. In-process, QML never receives them. |
| N6 | Originals and video | Originals are plain files on disk; video plays from `file://` through `QMediaPlayer`. A remote video that is still downloading plays from `MediaStreamServer` (13 Dec 2026): 127.0.0.1 only, one random 128-bit token per file, GET/HEAD with Range, serving only the cache file that `SafeFetcher` is writing. Since 17 Dec 2026 that file is fetched in ranges (`RangeDownload`): what the player waits for comes first, so a skip ahead or an index at the end of the file does not wait for everything before it; leaving the video stops the download and keeps its bytes for coming back. A skip is one request from where its picture can start, and it goes over a second connection that is kept open for it, so it does not wait behind the data still arriving for the place left (18 Dec 2026). Each video gets a player of its own (`VideoPlayback`), because Qt's macOS backend crashes when one is reused or deleted while it loads. | The old `RangeDevice`/`StreamProxy` stay deleted. The loopback server came back because playback waited for the whole download, and Qt's macOS backend cannot stream from a growing `QIODevice`: it reads the device on the main thread and spins on short reads, so video stalls. |
| N7 | Image derivatives | Qt image I/O (`QImageReader` scaling, WebP via `qtimageformats`), cached on disk. Fall back to libvips only if quality or format gaps show up (section 5). | Acceptance test is "looks as good as now". |
| N8 | UI/backend boundary | Typed controllers and list models. A temporary `Api.call(path)` shim keeps pages working during migration. | Lets QML pages move one at a time. |
| N9 | Threading | One DB worker thread, one network thread pool, one image-decode pool. GUI thread never touches SQLite or blocks on I/O. | Performance is the reason for this migration. |
| N10 | Legacy data | One-time importer (`tools/import-legacy`), read-only against the old data dir. | Section 10. |

---

## 2. What the server does today, and where it goes

| Server area (lines) | Native owner | Notes |
|---|---|---|
| `auth/*`, `secrets/cipher`, `auth/rate-limit` (~460) | **deleted** | Credentials move to keychain (N4). |
| `app.ts`, `health.ts`, `http/*`, `version.ts` (~330) | `Backend` facade, startup checks | No routing layer. |
| `db/schema.ts`, `db/index.ts` (~790) | `src/store/` | Migrations as embedded SQL, versioned. Refuse a newer schema than the build. |
| `sources/gelbooru.ts`, `sources/routes.ts`, `sources/date-id.ts` (~760) | `src/source/` | HTTPS client, normalization, autocomplete, date-bound probing, `posted_id_samples`. |
| `library/save.ts`, `collections.ts`, `tags.ts`, `search.ts`, `query.ts`, `rating-tags.ts`, `cover-color.ts`, `removal.ts`, `retention.ts` (~2.6k) | `src/library/` | Favorites, albums, saved searches, local search, covers, undoable removals. |
| `library/worker.ts`, `original.ts`, `transfer.ts` (~530) | `src/jobs/` | Original downloads: lease, retry, hash verify, progress. |
| `library/collection-import.ts`, `import.ts` (~1.7k) | `src/jobs/` | Collection imports from searches and Gelbooru favorites; archive import. |
| `library/export-zip.ts`, `backup.ts`, `maintenance.ts` (~330) | `src/library/export`, `src/store/backup` | zlib ZIP writer. Maintenance mode becomes an internal write lock. |
| `media/policy.ts`, `derivative.ts`, `serve.ts`, `refs.ts`, `range.ts` (~890) | `src/media/` | Derivatives and file access. Refs and Range logic disappear (N5, N6). |
| `workspaces/*` (~420) | `src/library/workspaces` | Keep checkpoints. Drop claim/heartbeat/release leases (one process). |

Deliberate divergence from the legacy local search (`query.ts`), which explained grouping, `score:` and `id:` as unsupported: Favorites and album search use Gelbooru's syntax where the library has the data, so a query works the same locally and in exploration. OR: `{a ~ b ~ c}` matches posts with any of the terms; groups and plain terms combine with AND; loose `~a ~b` terms form one more group; terms may be negated (`{a ~ -b}`); groups do not nest, and a malformed group is explained instead of searched. `*` wildcards match tags (`*_hair`, `blue_*`). Meta-tags read the stored snapshot: `rating:` (also `g`/`s`/`q`/`e`, `safe`), `score:`, `width:`, `height:` and `id:` (the post id) with `>`, `>=`, `<`, `<=`, `=`, and `md5:` (the file name's MD5, `prefix*` allowed); an unreadable value is explained. Unlike Gelbooru, meta-tags may sit inside OR groups. Parentheses that group (not those of a tag name, `saber_(fate)`), the word `or` and the meta-tags the library has no data for (`date:`, `sort:`, `user:`, `fav:`, `pool:` ...) stay unsupported. The vectors stay as they are; `tst_libraryvectors` skips the cases that use these, and `tst_localquery` covers the native syntax.

---

## 3. Architecture

```text
src/
  core/        unchanged: pure logic ported from TypeScript (QtCore only)
  store/       SQLite connection, migrations, DbThread, typed statements
  source/      GelbooruClient (QNetworkAccessManager), normalizers, DestinationPolicy
  media/       DerivativeService, ImageCache, VideoPoster, OriginalStore
  library/     FavoriteService, AlbumService, SavedSearchService, SearchService,
               WorkspaceService, RemovalService, ExportService
  jobs/        JobQueue, OriginalDownloader, CollectionImporter
  backend/     Backend (facade), Settings, SecretStore, RedactingLogger
  app/         executable, QML, controllers/models bound to backend services
```

Rules:

- `core/`, `store/`, `source/`, `media/`, `library/`, `jobs/` link no QtQuick. They are testable headless.
- Services return results through `std::expected`-style types or signals, never by throwing across threads.
- A single `DbThread` owns the write connection. Reads may use short-lived read connections (WAL). All calls from the GUI are asynchronous.
- QML never sees upstream URLs, API keys or file paths it did not ask the backend to resolve (the AGENTS.md rule "media and API calls go through the backend only" stays true, with "backend" now in-process).

### UI boundary (N8)

Phase A keeps `Api.call(method, path, body, cb)`, but its transport becomes an in-process `LocalRouter` mapping the current paths to service calls. Pages keep working while services are built.
Phase B replaces each page's `Api.call` use with a typed controller or model (`FavoritesModel`, `AlbumModel`, `SearchController`, `JobsModel`, `SettingsController`). Phase C deletes `LocalRouter` and the shim.

Done (30 November 2026): services expose typed methods (`void op(args..., Reply)`, `backend/result.h`), controllers call them directly, and the router, the page-data layout and HTTP status codes are gone. Errors carry a `code` only. Library writes check `Service::refuseWrite` during backup and restore.

Polling disappears: jobs, imports and library changes emit signals. The 2 s timers in `library-refresh` and the task bar go away.

---

## 4. Data layout and schema

```text
<AppData>/Panbooru/
  library.sqlite            (+ -wal, -shm)
  originals/ab/cd/<sha256>.<ext>
  derivatives/<recipe>/ab/cd/<id>.<webp|jpg|png>
  cover-previews/
  tmp/
<Cache>/Panbooru/           disposable: decoded thumbnails, Gelbooru JSON, tag cache
```

Keep from the current schema (names may be cleaned up): `media_objects`, `saved_items`, `post_snapshots`, `favorites`, `albums`, `album_items`, `saved_searches`, `removal_actions`, `removal_memberships`, `source_tags`, `derivatives`, `jobs`, `collection_imports`, `workspaces`, `posted_id_samples`.

Drop: `owner`, `sessions`, `source_credentials`, `workspace_leases`.

Change:

- Store timestamps as UTC milliseconds, as today.
- Add `schema_migrations` with an integer version and checksum, as today. Migrations are append-only.
- Add indexes that the server relied on SQLite scans for. Measure first (section 11).
- `jobs.file_url` and `post_snapshots.snapshot` stay as stored, but the stored URL is only ever read by the backend.

The importer (section 10) is a table-to-table copy for the kept tables, because the shapes match.

---

## 5. Media pipeline

**Recipes** (from the server; match visually, not byte for byte):

| Recipe | Output | Notes |
|---|---|---|
| `thumb` | fit inside 320x320, JPEG q85 (WebP q75 with alpha), no upscaling | Source is the upstream thumbnail when one exists, else the original. JPEG because the gallery decodes thumbs in bulk: 0.16 ms against 0.39 ms for WebP at 320 px, for about twice the bytes (`tests/bench_thumbdecode.cpp`, 30 Nov 2026). Older WebP thumbs stay valid. |
| `display` / `sample` | fit inside 1920x1080, WebP q75 | |
| `backdrop` | fit inside 48x48, blur 6, WebP q40 | Replace with a GPU blur on a 48 px image if cheaper. |

Rules carried over:

- Apply EXIF orientation. Never upscale.
- Decode limits: refuse sources over 16.7 megapixels (268 megapixels for JPEGs, which libjpeg decodes
  scaled down) or 32 MiB for derivative work; never decode a full-size original into memory for a thumbnail. Use `QImageReader::setScaledSize` / `setAutoTransform`.
- Animated GIF, animated WebP and APNG: thumbnails and previews use the first frame and carry a `static-preview` label. The viewer plays the original.
- Failure policy from the spec: retry once after 1 s, then a per-tile retry state.

**Image provider:** `QQuickAsyncImageProvider` reading `derivatives/` first, generating on a decode pool on a miss, with a memory LRU in front. Priority: visible tiles, then adjacent viewer posts, then lookahead; cancel stale requests when rows scroll away.

**Video:** `QMediaPlayer` (through `VideoPlayback`) plays the original from disk; a remote video not cached yet plays over `MediaStreamServer` while it downloads (N6), first frame after a few hundred KB. Posters come from the upstream thumbnail when available, otherwise a first-frame grab with `QVideoSink`. Verify H.264, VP9, AV1 on both platforms with the bundled FFmpeg.

**Quality gate:** before Phase 4 closes, render the same 200 library images through the current server and through the native pipeline and compare visually side by side (and by SSIM as a sanity number). Gaps (AVIF, animated WebP quality, WebP encode speed) trigger the libvips decision, not before.

---

## 6. Gelbooru source

- Direct HTTPS from the app with `QNetworkAccessManager` on a network thread. Endpoints used today: post search, post by id, tag lookup, autocomplete, count and date bounds, favorites listing for import.
- Security rules moved from `media/policy.ts`, applied to every outbound fetch (API and media):
  - HTTPS only, no userinfo, no fragment, no explicit port, no query on media URLs, no IP literals.
  - Host allow-list (the configured Gelbooru and media hosts, and SauceNAO's one search address for
    its own request kind).
  - Media path pattern check; reject `..`.
  - Resolve DNS, reject loopback, private, link-local, CGNAT and documentation ranges, for IPv4 and IPv6.
  - Redirects are refused.
- Credentials are read from `SecretStore` at call time and appended to the request by one function. The logger redacts query parameters and headers at that boundary.
- Rate limiting and backoff on `429` and `5xx`, with a visible state in the UI. Never loop.
- Validate button: probes with the credentials and stores `validated`.
- Tag, autocomplete and date-bound results are cached in `source_tags` and `posted_id_samples`, as today.

Other boorus (design: [multi-booru](superpowers/specs/2026-12-17-multi-booru-design.md)):

- Gelbooru-engine sites can be added in Settings. `BooruRegistry` stores one `BooruProfile` per booru and
  is the only owner of the network allow-list: each booru has its own API host, media hosts and icon host,
  and a URL goes only to the booru that owns its host. The list grows only through `BooruSetup`, which
  probes a typed address (at most eight requests) before anything is stored. A switched-off booru keeps
  media-only destinations so saved posts still download (its key can't be checked either); a removed one
  gets none.
- `SourceService` keeps one `GelbooruClient` per booru and translates Gelbooru query syntax to the booru's
  (`core::translateQuery`). XML replies are converted to the JSON shape the one normalizer reads. The
  replies of other boorus are checked locally for rating and blacklist.
- Posts are addressed by a post key outside `src/backend/source/`: `123` on Gelbooru, `rule34.xxx:123`
  elsewhere. The library stores the booru with each saved post; an md5 match links the same file only
  between different boorus.
- Credentials are stored per booru (`booru.<id>.*`; Gelbooru's keys keep their names) and sent only to that
  booru's API host. A reply of HTTP 200 that carries an authentication error is rejected credentials, not
  an empty result.
- Icons are fetched once at add time (later for boorus that never had a try), stored as 32 px PNG and shown
  through `image://booru/<id>`.
- A Multi-Booru view asks every usable booru at once. `MultiFeed` (`src/app`) runs one page stream per
  booru, and `core::FeedMerge` decides which post is placed next and merges copies with the same md5. A
  placed post never moves. A slow or failed booru never holds up the others. A safe workspace asks
  Gelbooru alone.
- `TagMatcher` finds each booru's name for a typed tag: a correction, the same name, another spelling, a
  qualifier added or removed, or a match learned from duplicates. The matches are stored per booru in
  `tag_matches`, misses included (schema 14). `SourceService::searchMatchedOn` uses them.

---

## 7. Jobs

Two durable queues in SQLite, resumed on startup:

1. **Original downloads** (`jobs`): states queued, leased, done, failed, dismissed. Lease 30 s, retry delay 1 s with backoff, per-job progress, expected-hash check, temp file then atomic promote into `originals/`. Pause-all and resume-all remain. A crash is recovered by lease expiry. A rate limit and a host that can't be reached are waited out, not counted as attempts. The wait holds back all originals of that host, and only them; then one asks whether it is back. Saving a post again whose original was cancelled, dismissed or failed downloads it afresh, from the copy being saved. An original still waiting takes the newly saved copy instead, a running one only if it fails.
2. **Collection imports** (`collection_imports`): add or remove a search result or a Gelbooru favorites list into favorites or an album; page size 20; cursor and excluded ids persisted; lease 60 s. A page that can't be applied (its album was deleted, the disk is full) fails the import without moving the cursor, so Retry takes it again.
3. **Search downloads** (`search_downloads`, native only): every post of a search into a folder outside the library, walked by id in batches of 100, one file at a time, resumable; see [features/search-downloads.md](features/search-downloads.md).

Native changes:

- A `JobQueue` object on a worker thread claims work, emits `jobChanged` signals, and exposes a `JobsModel` for the task bar. No polling.
- The 30 s and 60 s leases exist to survive process death across HTTP requests. In-process they become a startup recovery step plus an in-memory "claimed" flag. Keep the persisted fields so a crash is still recoverable.
- Quitting: stop claiming, let in-flight transfers finish for a short grace period, then persist and exit. Resume on next launch.

---

## 8. Workspaces

Keep: named workspaces, their serialized view list and checkpoint, ordering by last access, the existing `core/workspace` logic.

Remove: claim, heartbeat and release of a per-tab lease. A second app instance is prevented with a lock file and a "already running" message instead.

Deliberate divergence from the web client's progress (`progress.ts`): review progress is a curation aid, not a "last viewed" marker. The ported functions and their vectors stay as they are; native additions (`trackedFurthest`, `viewedPostId`, `progressLeft`, `reviewedTitle`, and a per-view `lastViewedId` in the checkpoint) have their own native tests.

- **Reviewed frontier** (`furthest`): advances only while an album is armed for the view, from moving forward in the viewer, adding a post to the armed album from its tile, or "Mark reviewed up to here". Favorites don't move it. It is kept, but hidden, while no album is armed. The gallery draws it as a gold boundary through the gaps ("Reviewed up to here · N left"), the dock shows "N left of total", and Continue opens the next unreviewed post. Jumps of 24 or more offer Undo.
- **Last viewed** (`lastViewedId`): the post last opened in the viewer, in either direction, whether or not an album is armed. Neutral ring on its tile; without an armed album the dock offers "Back to last viewed" while it is off-screen.

---

## 9. Export, import and backup

- **Export:** `ExportService` writes a ZIP (stored or deflate) of originals through zlib, with a manifest. Streams to the Downloads folder; progress as a job.
- **Archive import:** keep the `panbooru-archive-1` manifest reader so existing archives keep working.
- **Backup:** a "Back up library" action copies `library.sqlite` (using the SQLite backup API) plus `originals/`, `cover-previews/` and the app's own preferences into a chosen folder (never those macOS keeps for all apps; restoring an older backup that holds them skips them). The previews are part of it because the cover of a removed post can't be made again; backups without them still restore. Restore is the reverse into an empty data dir. This replaces the server's maintenance mode; writes are blocked while it runs, and a page of a collection import that arrives meanwhile is applied afterwards. Leaving Settings does not stop it; quitting does, and removes the unfinished folder.
- Schema versions newer than the build are refused with a message, in a dialog before the app closes; so is any other library that can't be opened or upgraded.

---

## 10. Moving the existing library

`tools/import-legacy` (a small CLI that shares the `store` code, and later a menu action):

1. Input: a legacy data directory (the folder containing `db/panbooru.sqlite` and `media/`). Opened **read-only**. Refuse if the Node server is still running against it (check the WAL lock).
2. Copy rows for the kept tables into a fresh native database inside one transaction.
3. Files: hard-link, else copy, `media/originals/**` into `originals/`. Verify each against `media_objects.content_hash`; report mismatches and missing files instead of dropping them silently.
4. Skip `derivatives` and `cover-previews`; regenerate them lazily. (The current library is about 2.3 GB of media and 27 MB of database.)
5. Gelbooru credentials are not decrypted. The user re-enters them once in Settings.
6. Print a verification report: row counts per table, item and album counts, file counts, byte totals, orphans. Counts must match the legacy library exactly before the importer is called done.

The importer is run against a **copy** of `data/` first. It never writes to the legacy directory.

---

## 11. What gets removed from this repo

- `src/net/` (ApiClient, cookie jar, error envelope, RangeDevice, StreamProxy, Downloader's HTTP path) and its tests.
- Login and Setup pages; the `unauthorized` routing; `serverUrl` setting; `PANBOORU_SERVER_URL`, `PANBOORU_COOKIE_FILE`.
- `src/core/devalue` and every `pageData` call (the SvelteKit `__data.json` reads for Favorites and albums).
- `tools/server/`, `docs/API.md` (kept in git history), the `tests/contract` placeholder.
- Server-side dev flags that no longer make sense (`PANBOORU_AUTO_WORKSPACE` can stay as a dev flag).

---

## 12. Phases

Sizes are relative: S is days, M about a week or two, L several weeks.

| Phase | Deliverable | Size | Exit criteria |
|---|---|---|---|
| 0. Spike | Native DB, one search through `GelbooruClient`, one tile through the image provider, in a throwaway window. Measure thumbnail decode on 10k items. | S | Scrolling and decode meet the performance budget (section 14). Image quality sample approved by eye. |
| 1. Foundation | `store/` with migrations, `Backend`, `SecretStore`, redacting logger, `LocalRouter` shim, app starts with no network. Login and Setup pages removed. | M | App boots to the library with an empty database; settings page stores credentials in the keychain. |
| 2. Source | Search, tags, autocomplete, date bounds, post fetch, destination policy, rate limiting. Explore page runs on native calls. | M | Explore works end to end with real Gelbooru credentials; policy tests cover every rejected-URL class. |
| 3. Library | Favorites, albums, saved searches, local search, removals and undo, covers, workspaces. | L | Favorites, Albums, Saved pages and the viewer's actions work on native calls; no `pageData` remains. |
| 4. Media and jobs | Derivatives, image cache, video posters, original downloads, collection imports, ZIP export, archive import, backup. `StreamProxy` and `RangeDevice` removed. | L | Real library imports and plays; quality gate (section 5) passed; crash-and-resume test for both queues. |
| 5. Importer | `tools/import-legacy` with verification report, run against a copy of the real data. | M | Report counts match legacy; app opens the imported library and a sample of items match what the web app shows. |
| 6. Cutover | Delete `net/`, shim, `LocalRouter`, server tooling. Update docs and AGENTS.md. Packaging. | M | `ctest` green with no network; app runs with the Node server stopped. |

Phases 2 and 3 can overlap after Phase 1, because they touch different services. Phase 4's media half can start after Phase 0.

---

## 13. Rules and docs that change

AGENTS.md currently says the server is a black box and its source is never read. For this effort that changes:

- The server's source may be read as a **reference** while writing native services. The server is still not modified, not built from here, and not a dependency.
- Invariants that remain: never log passwords, tokens, Gelbooru ids or API keys (one redacting logger); never commit `.env`, key files, cookies or data directories; no direct third-party URLs from QML; ported logic gets a vector case before it changes.
- Invariants that are retired at cutover: "never send an `Origin` header" and everything about cookies.
- New invariant: the DB is touched only from `DbThread`.
- Back and forward: two buttons in the navigation pill at the left of every page's top row, and a two-finger trackpad swipe outside the viewer, next to the mouse side buttons and Cmd/Ctrl+[ and ]. Design: `docs/superpowers/specs/2026-12-20-back-forward-navigation-design.md`.
- Search bar and filters (design: `docs/superpowers/specs/2026-12-22-search-bar-filters-design.md`):
  - One navigation pill (`NavPill`: sidebar toggle, Back, Forward; in the compact layout the toggle opens the sidebar's drawer), 6 px before the page's row. Hiding or showing the sidebar slides it like the viewer's info panel (200 ms, instant with reduced motion).
  - One search pill (`SearchRow`): save search, query, post count, failed boorus, pinned filters, filter button (its badge counts changed filters that are not in the bar) and search button. The selection controls take its place during a multi-selection.
  - Pins are one preference for the whole app (`panbooru-search-pins`, default Rating and Order). Fixed order: Rating, Media, Posted, Order, Booru, Blacklist. Bar items are icons only (16 px).
  - The filter list (`FilterList`) has every filter the page has, with its control and pin in the row. Posted and Booru open in place. Rating, Media and Posted wait for Search; Order, Booru and Blacklist apply at once. A click on the pinned Booru item opens the booru menu, where Multi-Booru is a switch.
  - A safe workspace has no Rating filter at all. A view whose own rating filter has no General offers "Show General".
  - Thumbnail size is in Settings and the View menu (Larger and Smaller thumbnails, Cmd/Ctrl + and -); the compact filters sheet keeps Gallery options.
  - The compact layout has the same pill without pinned items; its filter button opens `FiltersSheet`. "Choose a booru" and inverted dates open that filter's own popover there.
  - Motion, an exception to the no-animation default that the owner asked for: the list and popovers opening and closing, sections, the list's Search button, bar items and the order icon. Reduced motion turns it off. An opening section slides down 6 px with the space above it. A view switch changes the bar without animation.
- The viewer navigates with a horizontal two-finger trackpad swipe (the post follows the fingers) and one post per mouse-wheel notch, at the initial zoom only. This supersedes the spec snapshot's "no trackpad next/previous navigation" rule, which existed because Firefox could not report gesture phases. Design: `docs/superpowers/specs/2026-12-13-trackpad-swipe-navigation-design.md`.
- Compact layout (window under 700 px, `Shell.compact`): every screen has one, with touch targets of at least 48 px and gestures by touch; at 700 px and wider nothing changes. As built: `docs/features/phone-layout.md`. Design: `docs/superpowers/specs/2026-12-22-phone-screens-design.md`.

Also update `README.md` (build and run without a server), `docs/spec/SOURCE.md` (the spec snapshot is now the only product reference), and mark `PORT-PLAN.md` sections 2, 5.1 and 5.3 as superseded.

---

## 14. Testing and performance

- **Service tests (Qt Test):** every service runs against a temp SQLite file. These replace the contract tests that needed a live server.
- **Golden vectors:** `core/` vectors stay. Add vectors for query and sort behavior that the local search reimplements (rating, media type, `date:` windows, sort orders), generated once from the TypeScript originals.
- **Fake upstream:** a local test server that serves recorded Gelbooru responses, so source and job tests are deterministic. The destination policy has a test-only host hook.
- **Crash tests:** kill the process mid-download and mid-import; relaunch; assert exactly-once outcome.
- **Redaction test:** feed credentials through every logging path and assert they never appear.
- **Performance budget:** 10,000 loaded items scroll smoothly on a mid-range laptop; cold start under 1 s to the library view; thumbnail cache hit under 2 ms; memory ceiling set per decoded-size limit. Measure in Phase 0 and track in CI-like local runs.
- **Import test:** the Phase 5 importer runs on a copy of the real data and its report is checked in as a build artifact, not committed.

---

## 15. Risks

| Risk | Mitigation |
|---|---|
| Qt image decode or WebP encode is slower or lower quality than sharp | Phase 0 measures it; libvips is the planned fallback (N7). |
| AVIF or animated WebP gaps in Qt plugins | Check library formats up front: count by extension in the legacy `media/`. |
| Behavior drift in local search, covers and removals (the largest server files) | Port from the spec first, then diff results against the legacy server on the imported library. |
| Data loss during import | Read-only source, copy not move, verification report, hash checks, run on a copy first. |
| Keychain differences across macOS and Linux | Hide behind `SecretStore`; file fallback with `0600`. |
| Scope: this is a rewrite of about 10k lines | Phase gates; the shim keeps the app working at every step. |
| Gelbooru API changes or rate limits | Single `GelbooruClient`, recorded fixtures, visible rate-limit state. |

---

## 16. Open decisions

1. **Keep the web app readable?** Until Phase 6 the Node server stays as the behavioral reference. Decide whether it is deleted or archived afterward.
2. **Keychain dependency:** adopt QtKeychain (third-party) or write the thin macOS and libsecret wrappers.
3. **libvips:** only if Phase 0 shows Qt is not good enough.
4. **Linux:** the plan keeps Linux in scope; it has not been run there yet.
5. **Sync between devices** is explicitly out of scope. Without a server there is no multi-device story; export and backup are the only portability.

---

## 17. Status

Updated 30 November 2026 from the git history and the test suites in `tests/`. "Implemented" means code and
Qt Test coverage exist; it does not mean hand-driven in the app unless said so.

| Phase | Implemented | Remaining |
|---|---|---|
| 0. Spike | Nothing separate. `tests/bench_library.cpp` (`ctest --preset bench`) measures the budgets on synthetic data: justified layout of 10k posts, the favorites page over 10k items, backend open, thumbnail generation and cache hits; all within budget on an Apple-silicon laptop (30 Nov 2026). `tests/bench_thumbdecode.cpp` compares thumb decode by format. `tests/bench_collection.cpp` times the real CollectionView on posts with 35 tags: 10k favorites are shown after 0.19 s, 300 after 7 ms (release build, 19 Dec 2026). Gallery rows are reused with their tiles; scrolling 3,000 favorites in the running app, the GUI thread was busy 4 % of the time (11 % before reuse) and frames rendered in 6 to 8 ms, so batching the per-tile squircle draws was not needed (30 Nov 2026). | Scrolling smoothness and memory with 10k loaded tiles, measured by hand on target hardware (the scripted run above had the window in the background, where macOS throttles frames). Image-quality gate against the Node server's output (section 5). |
| 1. Foundation | `src/store` (SQLite, migrations, `DbThread` with a writer and a read-only reader thread; read-only lookups such as thumbnails, search annotation and original info use the reader so they don't wait behind writes; schema version 5 indexes the hot lookups), `Backend` facade, typed service calls (no router), `SecretStore` (Keychain / secret-tool / 0600 file; the keychain probe and reads run off the GUI thread), redacting logger, single-instance lock. Tests: `tst_store`, `tst_secretstore`, `tst_redact`. | — |
| 2. Source | `GelbooruFetcher` and destination policy, Gelbooru client, settings. Tag names are HTML-entity decoded. Tests: `tst_source`, `tst_gelboorufetcher`, `tst_destinationpolicy`. | Whole-query export of a Gelbooru search (Favorites and album selections export through the local search, filters included); streaming date-bounds. (Fetches are pinned to the checked DNS answer.) |
| 3. Library | Items (save, dedupe, favorites, local search, removals and undo), albums, saved searches, covers (golden vectors), workspaces (no leases; checkpoint written synchronously on quit). Remote media refs are opaque hashes (`RemoteMedia`, `remote_media` table), kept for 90 days and for as long as a stored workspace uses them; QML never holds upstream URLs. The table also keeps the URLs of items that left the library, per booru, so a post still shown in Explore keeps its image and can be saved again. Tests: `tst_libraryitems`, `tst_albums`, `tst_cover`, `tst_workspaceservice`, `tst_libraryvectors`, `tst_safemodesweep`, others. | Album deletion is undoable (schema version 4). Views patch removals, item updates and additions from `Backend::delta` (an addition is placed in the view only with no query and the Date added sort); bulk changes and other sorts still reload the list. |
| 4. Media and jobs | Derivatives, in-process image provider, originals store, job queue, collection imports, archive import, ZIP export, backup and restore (with a Settings UI). Tests: `tst_media`, `tst_jobs`, `tst_collectionimport`, `tst_archiveimport`, `tst_backup`, `tst_crashresume`. | Quality gate and the libvips decision (open decision 3). |
| 5. Importer | `tools/import-legacy` with `--verify-only`, `--copy` and a verification report. Test: `tst_importlegacy`. | A run against a copy of the real library, with counts checked against the legacy server, is not recorded here. |
| 6. Cutover | Docs, AGENTS.md and README updated for the no-server model. `src/net`, the router, `core/devalue`, `docs/API.md` and the captured `docs/api` fixtures are deleted (reply shapes: `docs/library-shapes.md`). The dev preset builds with `-Werror`; an `asan` preset exists. | Packaging and signing. Linux has not been run. |
