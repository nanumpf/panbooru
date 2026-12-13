# Search Downloads Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Download every post of a Gelbooru search or saved search into a plain folder outside the library, as a durable, resumable task, with tag sidecars and a Panbooru manifest that another Panbooru can import.

**Architecture:** Pure helpers in `src/core/` (file name template, sidecars, manifest, batch query). A new migration adds two tables. A `SearchDownloadService` in `src/backend/downloads/`, modeled on `CollectionImportService`, walks the search by id in batches of 100 and writes files through `SafeFetcher` or copies them from the original store. The task bar shows downloads next to imports; a QML sheet starts them; `ArchiveImportService` gains a folder import.

**Tech Stack:** Qt 6, C++20, QML, SQLite, Qt Test.

**Spec:** `docs/features/search-downloads.md`

## Global Constraints

- Folder output only. No ZIP, no CBZ, no "update" of an earlier download.
- Batches of 100, newest first, `sort:id:desc`, cursor = lowest id of the finished batch; never `pid` > 0.
- Default template `{id}.{ext}`. Temp suffix `.panbooru-part`. Manifest file `.panbooru.json`, format `panbooru-download-1`. Sidecar names `<file>.json`, `<file>.xmp`, `<file>.txt`.
- A post fails at most 3 times (waits 1 s, 2 s between attempts) before it is skipped; a rate limit (`FetchResult::errorCode == "RATE_LIMITED"`) waits `retryAfterMs` and costs no attempt.
- SQL only on `DbThread` (`backend().db().run/read`). No file I/O on the GUI thread: hashing, copying and writing sidecars or the manifest run on the service's `QThreadPool`.
- All network through `Backend::fetcher()` (media) and `GelbooruClient` (API). QML never gets an upstream URL or an absolute path it did not pick itself.
- Never write or log API keys, user ids, `file_url`/sample URLs, request URLs, library paths, workspace names. Log through the redacting logger (`src/backend/log.h`).
- No middle dot as a separator anywhere in UI text or docs.
- `-Wall -Wextra -Wpedantic -Werror` (dev preset). New `.cpp/.h/.qml` files are picked up by globs; no CMake edits needed.
- Commit style: `<Area>: <summary>` plus the `Co-Authored-By` trailer. Each task ends with `cmake --build --preset dev && ctest --preset dev` green before its commit.

## Review Focus

1. A query that carries its own `sort:` or `id:` terms, or `{a ~ b}` groups: `sort:` is dropped, the id bound is merged, groups survive (Task 3 test `batchTagsKeepsGroupsAndUserIdTerms`).
2. The destination folder disappears mid-run (unplugged drive): the task fails with `Folder is not available`, Retry continues without rewriting finished files (Task 7 test `missingFolderFailsAndRetryContinues`).
3. A template without `{id}`/`{md5}` gives two posts the same name: the second gets ` (2)`, and a resume gives every post the same name it had (Task 6 test `collidingNamesStayStableAcrossRestart`).
4. A crash after a rename but before the record: the file is adopted, not written again as ` (2)` (Task 6 test `renamedButUnrecordedFileIsAdopted`).
5. Tags with `/ : * ? " < > |`, control characters, Windows device names or a tag list longer than the byte budget: the name is safe and at most 200 UTF-8 bytes before the extension (Task 1 tests `unsafeCharacters`, `reservedNames`, `byteBudget`).

---

### Task 1: File name template (core)

**Files:**
- Create: `src/core/filenametemplate.h`, `src/core/filenametemplate.cpp`
- Test: `tests/tst_filenametemplate.cpp`

**Interfaces:**
- Produces (namespace `panbooru::core`):
  - `struct TemplatePost { QString id; QString md5; QString ext; QString rating; double score = 0; double width = 0; double height = 0; QHash<QString, QStringList> tags; };` (`tags` keyed by category: `artist`, `character`, `copyright`, `meta`, `general`)
  - `struct TemplateToken { QString name; int n = -1; QString sep = QStringLiteral(" "); int max = -1; };`
  - `struct TemplatePart { bool isToken = false; QString text; TemplateToken token; };`
  - `struct ParsedTemplate { bool ok = false; QString error; QList<TemplatePart> parts; bool unique = false; };` (`unique`: contains `{id}` or `{md5}`)
  - `ParsedTemplate parseTemplate(const QString &text);`
  - `QString renderFileName(const ParsedTemplate &tpl, const TemplatePost &post);` (always ends in `.<ext>`)
  - `QString safeFileStem(const QString &stem, const QString &fallback);`
  - `QString numberedName(const QString &fileName, int n);` (`a.jpg`, 2 → `a (2).jpg`)
  - `inline constexpr int kMaxStemBytes = 200;`
  - `QStringList templateTokenNames();` → `id md5 ext rating score width height artist character copyright meta general`

Rules the tests pin:
- Tokens: `{name}` or `{name:opt=val:opt=val}`; options `n` (int ≥ 1), `sep` (any text without `}` or `:`), `max` (int ≥ 1, characters). Unknown token or option, unclosed brace, empty template → `ok == false` with an `error` naming it (`Unknown token {foo}`).
- Tag tokens render the category's tags in post order, the first `n`, joined by `sep`, then cut to `max` characters. Other tokens ignore options except `max`.
- An empty token drops the literal that follows it when that literal is followed by a token other than `{ext}`; otherwise it drops the literal before it when that literal follows a token.
- If the template has no `{ext}`, `.<ext>` is appended.
- Safe stem: NFC; `/ \ : * ? " < > |` and control characters become `_`; leading and trailing spaces and dots trimmed; Windows device names (`CON PRN AUX NUL COM1..COM9 LPT1..LPT9`, case-insensitive, with or without extension) get a leading `_`; cut to `kMaxStemBytes` UTF-8 bytes on a character boundary; empty → `fallback` (the post id).

- [ ] **Step 1: Write the failing tests** in `tests/tst_filenametemplate.cpp` (`class TestFileNameTemplate`), data-driven where it fits:
  - `defaultTemplate`: `{id}.{ext}` with id `10377120`, ext `mp4` → `10377120.mp4`; `unique == true`.
  - `tagTokens`: post with artist `[kantoku, wlop]`, template `{artist:n=1} - {id}.{ext}` → `kantoku - 10377120.mp4`; `{artist:sep=+}.{ext}` → `kantoku+wlop.mp4`; `{general:max=5}.{ext}` with general `[long_tag_name]` → `long_.mp4`.
  - `emptyTokenDropsSeparator`: `{artist} - {copyright} - {id}.{ext}` with no copyright → `kantoku - 10377120.mp4`; `{id} - {artist}.{ext}` with no artist → `10377120.mp4`.
  - `extAppended`: `{id}` → `10377120.mp4`.
  - `parseErrors`: `{foo}`, `{id`, `{artist:x=1}`, `` (empty) → `ok == false`.
  - `unsafeCharacters`: artist `a/b:c*d?"e<f>g|h` → stem `a_b_c_d__e_f_g_h`.
  - `reservedNames`: template `{general}` with general `[con]` → `_con.jpg`.
  - `byteBudget`: 150 tags of `日本語` with `{general}` → stem ≤ 200 UTF-8 bytes, valid UTF-8, ends with `.jpg`.
  - `numbered`: `numberedName("a.jpg", 2) == "a (2).jpg"`, `numberedName("noext", 3) == "noext (3)"`.
- [ ] **Step 2: Run** `cmake --build --preset dev --target tst_filenametemplate && ./build/dev/tests/tst_filenametemplate` → fails to compile (no header).
- [ ] **Step 3: Implement** the interface above in `src/core/filenametemplate.{h,cpp}` (QtCore only).
- [ ] **Step 4: Run** the test again → all pass. Then `cmake --build --preset dev && ctest --preset dev` → green.
- [ ] **Step 5: Commit** `git add src/core/filenametemplate.* tests/tst_filenametemplate.cpp && git commit -m "Core: file name template for downloads"`

### Task 2: Sidecars and the download manifest (core)

**Files:**
- Create: `src/core/sidecars.h`, `src/core/sidecars.cpp`, `src/core/downloadmanifest.h`, `src/core/downloadmanifest.cpp`
- Test: `tests/tst_sidecars.cpp`, `tests/tst_downloadmanifest.cpp`

**Interfaces:**
- Produces (namespace `panbooru::core`):
  - `struct DownloadedPost { QString source = QStringLiteral("gelbooru"); QString id; QString md5; QString sha256; QString mime; QString rating; double score = 0; double width = 0; double height = 0; qint64 size = 0; QList<QPair<QString, QStringList>> tags; QString file; QStringList sidecars; };` (`tags`: categories in the order artist, character, copyright, meta, general, then any other, empty categories left out)
  - `QString postPageUrl(const QString &id);` → `https://gelbooru.com/index.php?page=post&s=view&id=<id>`
  - `QByteArray sidecarJson(const DownloadedPost &post);`
  - `QByteArray sidecarXmp(const DownloadedPost &post);`
  - `QByteArray sidecarText(const DownloadedPost &post);`
  - `QStringList sidecarKinds();` → `json xmp txt`
  - `struct DownloadManifest { QString name; QJsonObject search; QList<DownloadedPost> posts; };`
  - `inline constexpr const char *kDownloadManifestFormat = "panbooru-download-1";`
  - `inline constexpr const char *kDownloadManifestFile = ".panbooru.json";`
  - `QByteArray downloadManifestJson(const DownloadManifest &manifest);`
  - `std::optional<DownloadManifest> parseDownloadManifest(const QByteArray &json, QString *error = nullptr);`
  - `DownloadManifest mergeManifests(const DownloadManifest &older, const DownloadManifest &newer);` (union by `(source, id)`, `newer` wins, `newer`'s name and search)

Formats the tests pin:
- JSON sidecar (gallery-dl shape): `{"category":"gelbooru","id":<number>,"md5","width","height","rating","score","tags":"<all tags space-joined>","tags_<category>":"<space-joined>" per present category,"filename":<stem>,"extension":<ext>,"panbooru":{"format":"panbooru-sidecar-1","sha256","size","mime","page":<postPageUrl>,"tags":{"<category>":[...]}}}`. No `file_url`.
- XMP: one `rdf:Description` with `dc:subject` (`rdf:Bag` of every tag), `digiKam:TagsList` (`rdf:Seq`, `<category>/<tag>`), `lr:hierarchicalSubject` (`rdf:Bag`, `<category>|<tag>`); text XML-escaped; namespaces `x`, `rdf`, `dc`, `digiKam`, `lr` declared.
- Text: one tag per line, UTF-8, `\n`; namespaces for Hydrus: artist → `creator:`, character → `character:`, copyright → `series:`, meta → `meta:`, general → none, other → `<category>:`; then `rating:<rating>`.
- Manifest: `{"format":"panbooru-download-1","name","search":{...},"posts":[{"source","id","md5","sha256","size","mime","width","height","rating","score","tags":{"<category>":[...]},"page","file","sidecars":[...]}]}`. Parsing refuses another format, a post without `id`/`file`, a `file` containing `/`, `\` or `..`, and any top-level `credentials`/`sessions` key.

- [ ] **Step 1: Write the failing tests.** `tst_sidecars.cpp`: `jsonShape` (keys above, no `file_url`, `tags_artist == "kantoku"`), `xmpEscapesAndLists` (tag `a&b<c` appears as `a&amp;b&lt;c`; `artist/kantoku` and `artist|kantoku` present; parses with `QXmlStreamReader` without error), `textNamespaces` (`creator:kantoku`, `series:fate`, plain `smile`, last line `rating:general`). `tst_downloadmanifest.cpp`: `roundTrip` (write then parse gives equal posts), `rejects` (wrong format, `file: "../x"`, missing id, `credentials` key → nullopt with error), `mergeKeepsOlderPosts` (older {1,2}, newer {2',3} → {1,2',3}).
- [ ] **Step 2: Run** both tests → fail to compile.
- [ ] **Step 3: Implement** `sidecars.{h,cpp}` and `downloadmanifest.{h,cpp}`.
- [ ] **Step 4: Run** both tests → pass; full `ctest --preset dev` → green.
- [ ] **Step 5: Commit** `git commit -m "Core: tag sidecars and the download manifest"` (the four sources, two tests).

### Task 3: Batch query (core)

**Files:**
- Create: `src/core/downloadquery.h`, `src/core/downloadquery.cpp`
- Test: `tests/tst_downloadquery.cpp`

**Interfaces:**
- Produces (namespace `panbooru::core`):
  - `QString stripSortTerms(const QString &query);` (drops whitespace-separated terms starting with `sort:` or `order:`, case-insensitive, outside and inside `{ }` groups, and collapses spaces)
  - `QString batchTags(const QString &frozen, std::optional<qint64> fromId, std::optional<qint64> toId, std::optional<qint64> below);` → `frozen` + ` id:>=<fromId>` (when set) + ` id:<<min(toId, below)>` (when either is set) + ` sort:id:desc`, trimmed
  - `QString downloadFolderName(const QString &nameOrQuery);` (safe stem via `safeFileStem`, `:` in `rating:general` becomes `_`, at most 80 characters, `download` when empty)
  - `inline constexpr int kDownloadBatch = 100;`

- [ ] **Step 1: Write the failing tests:** `stripsSort` (`cat sort:score order:id dog` → `cat dog`), `batchTagsBounds` (frozen `cat`, from 10, to 500, below 300 → `cat id:>=10 id:<300 sort:id:desc`; below unset → `id:<500`; nothing set → `cat sort:id:desc`), `batchTagsKeepsGroupsAndUserIdTerms` (frozen `{a ~ b} id:>5`, below 90 → `{a ~ b} id:>5 id:<90 sort:id:desc`), `folderNames` (`blue_sky rating:general` → `blue_sky rating_general`; empty → `download`; 200 characters → 80).
- [ ] **Step 2: Run** → fails to compile.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → pass; full ctest green.
- [ ] **Step 5: Commit** `git commit -m "Core: batch query for search downloads"`.

### Task 4: Schema version 9

**Files:**
- Modify: `src/store/migrations.cpp` (add `kV9`, append `{9, ...}`)
- Modify: `compose/store/src/main/kotlin/org/panbooru/store/Migrations.kt` (copy v9 verbatim), `compose/store/src/test/kotlin/org/panbooru/store/MigrationsTest.kt` (`1..9`, latest 9)
- Test: `tests/tst_store.cpp`

**Interfaces:**
- Produces the tables every later task uses:

```sql
-- v9: search downloads (docs/features/search-downloads.md). A download walks a frozen Gelbooru
-- query by id into a folder outside the library; one row per written or skipped post.
CREATE TABLE search_downloads (
	id text primary key,
	name text not null,
	folder text not null,
	search text not null,
	tags text not null,
	from_id integer,
	to_id integer,
	excluded_ids text not null default '[]',
	options text not null,
	safe integer not null default 0,
	state text not null check (state in ('queued', 'running', 'paused', 'failed', 'done')),
	phase text not null default 'walk' check (phase in ('walk', 'skipped')),
	cursor integer,
	total integer,
	error text,
	created_at integer not null,
	updated_at integer not null
);
CREATE TABLE search_download_files (
	download_id text not null,
	post_id integer not null,
	state text not null check (state in ('written', 'skipped', 'retry')),
	file text,
	sidecars text not null default '[]',
	size integer not null default 0,
	md5 text,
	sha256 text,
	mime text,
	post text not null,
	error text,
	primary key (download_id, post_id)
);
CREATE INDEX search_download_files_name ON search_download_files (download_id, file);
```

`search` is the descriptor JSON `{source, query, rating, media, postedFrom, postedTo}`; `options` is `{template, sidecars, limit, videos}`; `post` is the post's manifest fields JSON (`core::DownloadedPost` without `file`/`sidecars`).

- [ ] **Step 1: Write the failing test** in `tst_store.cpp`: `searchDownloadTables` — after open, `select count(*) from search_downloads` and `from search_download_files` succeed, and inserting a row with `state = 'bogus'` fails.
- [ ] **Step 2: Run** `./build/dev/tests/tst_store` → fails.
- [ ] **Step 3: Add `kV9`** with the SQL above (statements separated by `;\n`), and the Compose copy.
- [ ] **Step 4: Run** `tst_store` → pass; full ctest green. Then `cd compose && ./gradlew :store:testDebugUnitTest` → pass (skip with a note in the commit message if `JAVA_HOME`/SDK are missing).
- [ ] **Step 5: Commit** `git commit -m "Store: search download tables (schema 9)"`.

### Task 5: Download store (backend, DB side)

**Files:**
- Create: `src/backend/downloads/searchdownloadstore.h`, `src/backend/downloads/searchdownloadstore.cpp`
- Modify: `src/backend/jobs/collectionimportstore.h/.cpp` (move `mediaTag` out of the anonymous namespace and declare it: `QString mediaTag(const QStringList &selected);`)
- Modify: `src/backend/source/sourceservice.h/.cpp` (expose `static std::optional<QString> frozenSearchTags(const QString &query, const QStringList &ratings, const core::BlacklistList &blacklist, bool safe);` = existing `searchTags` + `core::searchBlacklistTerms` terms, exactly what `searchWith` sends)
- Test: `tests/tst_searchdownloadstore.cpp`

**Interfaces:**
- Consumes: Task 4 tables; `core::DownloadedPost`, `core::DownloadManifest` (Task 2).
- Produces (namespace `panbooru::backend::downloads`):
  - `struct DownloadRow { QString id, name, folder, tags, state, phase, error; QJsonObject search, options; QSet<QString> excluded; std::optional<qint64> fromId, toId, cursor, total; bool safe = false; int limit() const; bool videos() const; QString templateText() const; QStringList sidecarKinds() const; };`
  - `struct NewDownload { QString name, folder, tags; QJsonObject search, options; QStringList excludedIds; std::optional<qint64> fromId, toId; bool safe = false; };`
  - `QString insertDownload(QSqlDatabase &db, const NewDownload &d, qint64 now);` (uuid id, state `queued`)
  - `std::optional<DownloadRow> readDownload(QSqlDatabase &db, const QString &id);`
  - `int recoverRunning(QSqlDatabase &db);` (`running` → `queued`)
  - `std::optional<DownloadRow> claimNextDownload(QSqlDatabase &db, qint64 now);` (oldest `queued` → `running`)
  - `bool isRecorded(QSqlDatabase &db, const QString &downloadId, qint64 postId);` (a `written` or `skipped` row)
  - `QSet<QString> recordedNames(QSqlDatabase &db, const QString &downloadId);` (case-folded `file` values)
  - `void recordWritten(QSqlDatabase &db, const QString &downloadId, const core::DownloadedPost &post, qint64 now);`
  - `void recordSkipped(QSqlDatabase &db, const QString &downloadId, qint64 postId, const QJsonObject &post, const QString &error, qint64 now);`
  - `bool commitBatch(QSqlDatabase &db, const QString &downloadId, qint64 cursor, std::optional<qint64> total, bool done, qint64 now);` (only while `running`; `done` → state `done`)
  - `bool setState(QSqlDatabase &db, const QString &id, const QString &from, const QString &to, const QString &error, qint64 now);` (`from` may be a `|`-separated set; returns false when the row was not in it)
  - `int queueSkipped(QSqlDatabase &db, const QString &id, qint64 now);` (`skipped` files → `retry`, row → `queued`, phase `skipped`; returns count)
  - `QList<qint64> retryPostIds(QSqlDatabase &db, const QString &id, int limit);`
  - `void deleteDownload(QSqlDatabase &db, const QString &id);` (row and its files)
  - `QJsonObject downloadView(QSqlDatabase &db, const DownloadRow &row);` → `{id, name, folderName, state, phase, error, written, skipped, total, bytes}` (`total` = `min(total, limit)` when a limit is set; `folderName` = last path component; never the full path)
  - `QJsonArray listDownloads(QSqlDatabase &db, bool safe);` (every row's view, newest first; with `safe` only rows with `safe = 1`)
  - `core::DownloadManifest manifestFor(QSqlDatabase &db, const DownloadRow &row);` (written files only)

- [ ] **Step 1: Write the failing tests** (`tst_searchdownloadstore.cpp`, using `jobstest::DataDir` and `Backend::db().runBlocking`): `insertClaimRecover` (insert → claim gives it as `running` → `recoverRunning` → `queued`), `recordAndView` (two written, one skipped → view `written 2, skipped 1`, `bytes` = sum of sizes, `folderName` without slashes), `commitOnlyWhileRunning` (paused row → `commitBatch` false), `queueSkippedFlow` (skipped → retry, `retryPostIds` returns it, phase `skipped`), `safeListing` (`listDownloads(db, true)` hides a non-safe row), `manifestHasOnlyWritten`.
- [ ] **Step 2: Run** → fails to compile.
- [ ] **Step 3: Implement** the store and the two small moves (`mediaTag`, `frozenSearchTags`; `searchWith` must call `frozenSearchTags` so both stay the same).
- [ ] **Step 4: Run** → pass; full ctest green (`tst_collectionimport`, `tst_source`, `tst_blacklistupstream` unchanged).
- [ ] **Step 5: Commit** `git commit -m "Downloads: store for search download rows and files"`.

### Task 6: Download service, the walk

**Files:**
- Create: `src/backend/downloads/searchdownloadservice.h`, `src/backend/downloads/searchdownloadservice.cpp`, `src/backend/downloads/downloadposts.h`, `src/backend/downloads/downloadposts.cpp`
- Modify: `src/backend/services.cpp` (add `backend.addService<SearchDownloadService>();` after `CollectionImportService`)
- Modify: `tests/jobsfakes.h` (`FakeFetcher::download` writes `mediaHandler(url)` bytes to `destFile` and answers 200; `std::function<std::optional<QByteArray>(const QUrl &)> mediaHandler;` nullopt answers `HTTP_404`; `QList<QUrl> downloads;`; `jobstest::gelbooruPost` gains `"md5"` = md5 hex of `mediaBytes(id)`, and `inline QByteArray mediaBytes(int id)` returns `"bytes-<id>"`)
- Test: `tests/tst_searchdownload.cpp`

**Interfaces:**
- Consumes: Tasks 1, 2, 3, 5; `GelbooruClient::request`, `SourceService::lookupTags`, `SourceService::dateBounds`, `OriginalStore::readInfo`, `Backend::fetcher()`.
- Produces:
  - `downloads::DownloadPost { qint64 id; QString md5; QString ext; QString rating; double score, width, height; QStringList tags; QUrl fileUrl; QJsonObject json; }` and `QList<DownloadPost> downloadPosts(const QJsonValue &json);` (from `gelbooru::normalizePosts` plus `md5` read from the raw post objects by id; posts without id, md5 or file URL are dropped; `ext` from `OriginalStore::extensionFor`)
  - `class SearchDownloadService : public Service` (namespace `panbooru::backend`):
    - `void create(const QJsonObject &request, Reply reply);` request `{source: "gelbooru"|"saved-search", query, rating[], media[], postedFrom?, postedTo?, timeZone?, excludedIds[], name, folder, template, sidecars[], limit, videos}` → `{download: view}`. BAD_REQUEST for a relative or empty `folder` (`Choose a folder`), a template that does not parse (its error), a folder that cannot be created (`Folder can't be written to`), or a safe workspace whose rating filter leaves nothing.
    - `void preview(const QJsonObject &request, Reply reply);` → `{total, existing}`: `total` from one `limit=1` request with the frozen tags; `existing` = posts in the folder's `.panbooru.json` (0 when none or unreadable).
    - `void pause(const QString &id, Reply)`, `resume`, `cancel`, `retry`, `retrySkipped`, `dismiss` → `{download}` (cancel and dismiss → `{removed: true}`); NOT_FOUND for unknown ids.
    - `void list(QObject *context, std::function<void(QJsonArray)> done);`
    - `void folderOf(const QString &id, QObject *context, std::function<void(QString)> done);` (absolute folder, app-side only, for reveal)
    - Test hooks: `void setRetryDelayMs(int ms);` (default 1000) and `bool busy() const;` and `Q_SIGNAL void idle();`

Behavior to implement (create):
- Freeze: `tags = stripSortTerms(frozenSearchTags(query, rating, backend().blacklist(), backend().safeMode()))` + `mediaTag(media)` + (`videos == false` → `-video`). `safe = backend().safeMode()`.
- Posted dates → `fromId`/`toId` through `SourceService::dateBounds`, as `CollectionImportService::create` does.
- `QDir().mkpath(folder)`; then `kick()`.

Behavior to implement (one pass of the walk, phase `walk`):
1. Claim the next row. Request `{s: post, q: index, tags: batchTags(row.tags, fromId, toId, cursor), limit: 100, pid: 0}`; API failure → retry the request after 1 s, 2 s, 4 s, then fail the row with `Gelbooru is not reachable` (auth errors at once: `Gelbooru rejected the credentials`).
2. `downloadPosts(json)`, minus excluded ids and recorded ids. Stop early when written + skipped reaches `limit` (when set).
3. `lookupTags` for the batch's distinct tags; tags it does not know count as `general`.
4. For each post, in order: render the name (`renderFileName`, then `numberedName` until the case-folded name is neither in `recordedNames` nor on disk, except that an existing file whose md5 equals the post's md5 is **adopted**: recorded, not written). Source of the bytes: `OriginalStore::readInfo` by `(gelbooru, id)` when `ready`, copied with `QFile::copy` to `<name>.panbooru-part`; otherwise `fetcher()->download(fileUrl, FetchKind::Media, part, ...)`. On the pool: md5 must match (else an attempt fails), sha256 and size computed, mime from `OriginalStore::sniffMediaMime`, rename `part` → `name`, write the chosen sidecars next to it. Then `recordWritten`.
5. After the batch: `commitBatch(cursor = lowest id in the batch, total from the reply's count, done = batch had < 100 posts or the limit is reached)`; write the manifest (Task 7 owns its triggers; here: after every batch and when done) as `mergeManifests(existing file, manifestFor(row))` through a temp file and rename.
6. On start, `recoverRunning`; before the first post of a claimed row, delete `*.panbooru-part` in its folder.

- [ ] **Step 1: Write the failing tests** (`tst_searchdownload.cpp`, FakeFetcher with `postsPage`-style JSON for `limit=100`, `mediaHandler` answering `mediaBytes(id)`): `downloadsAllPosts` (250 posts → 250 files `<id>.jpg` with the right bytes, 3 API requests with `id:<` bounds and no `pid` other than 0, state `done`, `.panbooru.json` lists 250), `copiesSavedOriginals` (a post saved with a ready original is copied, no media request for it, library tables unchanged: `select count(*) from saved_items` same before and after), `sidecarsWritten` (`sidecars: ["json","txt"]` → `<id>.jpg.json`, `<id>.jpg.txt`), `limitStopsEarly` (limit 30 → 30 files, done), `excludedSkipped`, `resumesAfterRestart` (FakeFetcher `hold` mid-batch, destroy the Backend, open again → finishes with each post once, no `.panbooru-part` left), `collidingNamesStayStableAcrossRestart` (template `{rating}.{ext}` → `general.jpg`, `general (2).jpg`, …; restart mid-way; final names unique and each post's name unchanged from before the restart), `renamedButUnrecordedFileIsAdopted` (pre-create `<id>.jpg` with the right bytes → no media request for it, no `(2)` file), `safeWorkspaceFreezesGeneral` (`backend->setSafeMode(true)` before create → every API `tags` contains `rating:general`; flipping safe mode off afterwards does not change later requests), `blacklistFrozen` (blacklist `-cat` at create; changing it afterwards does not change later requests).
- [ ] **Step 2: Run** → fails to compile.
- [ ] **Step 3: Implement** `downloadposts.*`, the service and the fake changes.
- [ ] **Step 4: Run** → pass; full ctest green.
- [ ] **Step 5: Commit** `git commit -m "Downloads: service that walks a search into a folder"`.

### Task 7: Download service, controls and failures

**Files:**
- Modify: `src/backend/downloads/searchdownloadservice.{h,cpp}`
- Test: `tests/tst_searchdownload.cpp`

**Interfaces:**
- Consumes/produces: the Task 6 methods (`pause`, `resume`, `cancel`, `retry`, `retrySkipped`, `dismiss`).

Behavior:
- Per-post failures (media 404, network, md5 mismatch): up to 3 attempts, waiting `retryDelayMs` before the second and twice that before the third; then `recordSkipped` with the error and go on. `RATE_LIMITED`: wait `retryAfterMs` (at least `retryDelayMs`), no attempt charged.
- Folder failures stop the row: `failed` with `Folder is not available` (folder missing at claim or at write), `Disk full` (`QFileDevice::ResourceError` or `QStorageInfo::bytesAvailable()` below the file size), `Folder can't be written to` (any other write or rename error). `retry` on a failed row → `queued` from the stored cursor.
- `pause`: `queued|running` → `paused`; a running pass stops after the current file and writes the manifest. `resume`: `paused` → `queued`.
- `cancel`: stops a running pass after the current file, deletes its `.panbooru-part`, writes the manifest, deletes the row. Finished files stay.
- `retrySkipped`: `done` with skipped > 0 → `queueSkipped`; phase `skipped` fetches each `retryPostIds` post with `{s: post, q: index, id: <id>}` and processes it as in the walk; a post that is gone (empty reply) stays skipped with `Deleted on Gelbooru`; when none are left → `done`.
- `dismiss`: `done|failed` → row deleted (files stay).
- Every visible change emits `Backend::changed("downloads")`.

- [ ] **Step 1: Write the failing tests:** `failingPostIsSkippedAfterThreeAttempts` (media 404 for one id → 3 media requests for it, file absent, view `skipped 1`, state `done`), `retrySkippedRecovers` (then mediaHandler answers → `retrySkipped` → file present, `skipped 0`), `rateLimitIsWaitedOut` (first media answer `RATE_LIMITED` with `retryAfterMs = 50` → post written, not skipped), `pauseAndResume` (pause mid-batch → state `paused`, no further media requests; resume → done, each post once), `cancelKeepsFilesAndManifest` (cancel mid-way → row gone, written files present, `.panbooru.json` lists them, no `.panbooru-part`), `missingFolderFailsAndRetryContinues` (remove the folder after the first batch → `failed` with `Folder is not available`; recreate it, `retry` → done; first batch's posts not fetched again), `dismissRemovesRow`.
- [ ] **Step 2: Run** → the new tests fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** → pass; full ctest green.
- [ ] **Step 5: Commit** `git commit -m "Downloads: pause, cancel, retry and folder failures"`.

### Task 8: Downloads in the task bar

**Files:**
- Modify: `src/backend/jobs/jobservice.h/.cpp` (`using DownloadsProvider = std::function<void(QObject *, std::function<void(QJsonArray)>)>; void setDownloadsProvider(DownloadsProvider);` `list` adds `searchDownloads: [...]`; `JobService` also reloads on `changed("downloads")` the way it does for `imports`)
- Modify: `src/backend/downloads/searchdownloadservice.cpp` (`start()` installs the provider, using `listDownloads(db, backend().safeMode())`)
- Modify: `src/app/tasklogic.h/.cpp`, `src/app/jobsmodel.cpp` (refresh on `changed("downloads")`)
- Modify: `src/app/qml/sidebar/TaskList.qml`, `src/app/qml/shell/Library.qml`, `src/app/qml/pages/TasksKitPage.qml` (one simulated download card)
- Test: `tests/tst_tasks.cpp` (TaskLogic tests live where `TaskLogic::update` is already tested; add there)

**Interfaces:**
- Consumes: `downloadView` shape from Task 5.
- Produces: `TaskLogic::update` result gains
  - `searchDownloads: [{id, title, state, tone, percent, detail, detailEnd, failure, skipped, actions}]` where `title` = `Download “<name>”`; `tone` = `running` (queued, running), `paused`, `failed`, `done`; `percent` = written+skipped over total (−1 when total unknown, 100 when done); `detail` = `140 of 1,204` (`core::formatCount` from `src/core/numberformat.h`); `detailEnd` = bytes (`core::formatBytes` from `src/core/tasks.h`); `failure` = the row's error; `actions` = running/queued: `pause, cancel`; paused: `resume, cancel`; failed: `retry, dismiss`; done: `show`, `retry-skipped` (when skipped > 0), `dismiss`.
  - `finishedDownloads: [{id, name, written}]`: rows that were not `done` in the previous snapshot and are `done` now.
  - Active, failed and caption: a running download counts as running work. With nothing else running and one running download, `caption` = its title and `captionEnd` = its percent; with several running tasks of any kind, the existing "N imports" wording becomes `N tasks`. A failed download counts in `failureCount`. `pausable`/`resumable` take downloads into account.
- `Library.qml`: a `SearchDownloadsController` instance (created in this task with only `act` and `reveal`; Task 9 extends it) and a `downloadAction(id, action)` handler → `act(id, action)`; for each `finishedDownloads` entry `Toasts.show(qsTr("Downloaded %1 posts to %2"), { action: Show in Finder / Show in folder → reveal })`.

- [ ] **Step 1: Write the failing tests** in `tst_tasks.cpp`: `downloadCardStates` (one view per state → actions and tone as listed), `downloadFinishedOnce` (running → done → `finishedDownloads` has it once, next update empty), `downloadCaption` (only one running download → caption `Download “blue_sky”`), and in `tst_searchdownload.cpp` `jobsListCarriesDownloads` (`JobService::list` reply has `searchDownloads` with the row).
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement** backend, TaskLogic, the minimal controller (`src/app/searchdownloadscontroller.{h,cpp}`, `QML_ELEMENT`, `BackendClient` + `QQmlParserStatus` like `ImportsController`; `act(id, action)` maps `pause resume cancel retry retry-skipped dismiss`; `reveal(id)` gets the folder through `folderOf` and opens it with `QDesktopServices::openUrl(QUrl::fromLocalFile(folder))`, `show` action = reveal), the TaskList repeater (icon `download`, `TaskCard` like the import cards, `note` = `%1 posts could not be downloaded` when skipped > 0), Library handler and toast.
- [ ] **Step 4: Run** → pass; full ctest green; `tools/dev/reload` → builds and reloads with no QML errors.
- [ ] **Step 5: Commit** `git commit -m "Tasks: search downloads in the task bar"`.

### Task 9: Download sheet and entry points

**Files:**
- Modify: `src/app/searchdownloadscontroller.{h,cpp}`
- Create: `src/app/qml/explore/DownloadSheet.qml`
- Modify: `src/app/qml/explore/Gallery.qml` (`bulkDownload`), `src/app/qml/pages/ExplorePage.qml` (hosts the sheet), `src/app/qml/sidebar/Sidebar.qml` (view row menu), `src/app/qml/pages/SavedPage.qml` (card menu)
- Test: `tests/tst_searchdownloadscontroller.cpp`

**Interfaces:**
- Consumes: Task 6 `create`/`preview`; Task 1 for previews.
- Produces on `SearchDownloadsController`:
  - `Q_INVOKABLE void preview(const QVariantMap &request, const QJSValue &callback);` → callback `{ok, total, existing, message}`
  - `Q_INVOKABLE void start(const QVariantMap &request);` → signals `started(QVariantMap view)` / `startFailed(QString message)`
  - `Q_INVOKABLE QVariantMap previewNames(const QString &templateText, const QVariantList &posts);` → `{ok, error, names: [up to 3 strings], unique}`; `posts` are Explore post maps (`remoteId`, `tags`, `rating`, `score`, `width`, `height`, `mediaType`). Synchronous, without tag categories: every tag counts as `general`, so tag tokens other than `{general}` render empty. Used while the lookup below runs, and in tests.
  - `Q_INVOKABLE void previewNamesAsync(const QString &templateText, const QVariantList &posts, const QJSValue &callback);` (same result, with categories from `SourceService::lookupTags`; the sheet shows this once it answers)
  - `Q_INVOKABLE QString folderFor(const QUrl &parent, const QString &name) const;` (local path `parent/downloadFolderName(name)`)
  - `Q_INVOKABLE QString displayFolder(const QString &path) const;` (home replaced by `~`)
  - Callback pattern as `AlbumsController::importInto(const QVariantMap &, const QJSValue &)`.

Sheet (`DownloadSheet.qml`, a `PbDialog` 560 px): properties `request` (query body), `name`, `samplePosts`. Rows exactly as in the spec's "Download sheet" section: title with faint count, File names (template `PbTextField`, three preview lines, the unique/repeat line, the faint token list), Tag files (three `PbCheckBox`: JSON on, XMP off, Text off), Which posts (`All` / `Newest` + number field, faint line), Videos (`Include` / `Leave out`), Folder (display path middle-elided + `Change…` → `FolderDialog`; the chosen folder is the parent, the name is appended), footer count + `Size is known once it runs` + `Cancel` / `Download`. Remembered in `Prefs`: `searchDownload/template`, `searchDownload/sidecars`, `searchDownload/videos`, `searchDownload/parent` (default `Downloads.directory`). `Download` calls `start` with the request plus `{name, folder, template, sidecars, limit, videos}` and closes; `startFailed` shows the message in the sheet's footer and keeps it open.

Entry points:
- `Gallery.bulkDownload()`: when `Selection.selectionQuery(selectionKey)` is set and `source === "gelbooru"`, emit `downloadSheetRequested(body, name, posts)` with `body = Selection.exportRequest(selectionKey, [])`, `name` = the view's query, `posts` = the first three loaded posts; ExplorePage opens the sheet. Other selections keep the ZIP path.
- Sidebar view row menu: `{ id: "download", label: qsTr("Download all…"), icon: "download", disabled: !viewRow.query.trim() }` after `save`; it follows the path `saveSearch` takes to reach the view and opens the sheet with `results.scopeOf(view)` as the body and the view's query as the name.
- SavedPage card menu: `{ id: "download", label: qsTr("Download…"), icon: "download" }` after `album`; body built like `createAlbumFrom` builds its import body (`source: "saved-search"`, query, rating, media, postedFrom, postedTo, timeZone), name = the saved search's name. The Saved page hosts its own `DownloadSheet`.

- [ ] **Step 1: Write the failing tests** (`tst_searchdownloadscontroller.cpp`, controller on a test backend with FakeFetcher): `startEmitsStarted` (valid request → `started` with the view), `startFailsWithoutFolder` (empty folder → `startFailed("Choose a folder")`), `previewNamesDefault` (`{id}.{ext}` on three posts → `<id>.jpg` ×3, `unique == true`), `previewNamesRepeat` (`{rating}.{ext}` → `unique == false`), `folderFor` (`file:///tmp/x`, `a:b` → `/tmp/x/a_b`).
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement** the controller additions, the sheet and the three entry points.
- [ ] **Step 4: Run** → pass; full ctest green; `tools/dev/reload` → no QML errors in `build/dev/dev-reload/app.log`.
- [ ] **Step 5: Commit** `git commit -m "Explore: download a whole search into a folder"`.

### Task 10: Import a download folder

**Files:**
- Modify: `src/backend/jobs/archiveimport.h/.cpp`
- Create: `src/app/qml/collections/ImportDownloadSheet.qml`
- Modify: `src/app/searchdownloadscontroller.{h,cpp}` (import entry), `src/app/qml/pages/AlbumsPage.qml` (tool row button)
- Test: `tests/tst_archiveimport.cpp`

**Interfaces:**
- Consumes: `core::parseDownloadManifest` (Task 2); `applyArchiveItem`, `OriginalStore::promoteFile`.
- Produces:
  - `struct DownloadFolderPreview { bool ok = false; QString error; QString name; int posts = 0; int existing = 0; int missingFiles = 0; };`
  - `void ArchiveImportService::previewDownloadFolder(const QString &folder, QObject *context, std::function<void(const DownloadFolderPreview &)> done);`
  - `void ArchiveImportService::importDownloadFolder(const QString &folder, const QString &destination, const QString &albumName, QObject *context, std::function<void(const ArchiveImportResult &)> done);` (`destination` = `favorites` | `album`; `album` finds or creates `albumName` the way `applyArchiveItem` does for `albums`)
  - Controller: `Q_INVOKABLE void previewImport(const QUrl &folder, const QJSValue &callback);` → `{ok, error, name, posts, existing, missingFiles}`; `Q_INVOKABLE void importFolder(const QUrl &folder, const QString &destination, const QString &albumName, const QJSValue &callback);` → `{ok, imported, existing, originals, skipped, message}`.

Behavior: each manifest post becomes an `ArchiveItem` (`source`, `remoteId = id`, `tags` = all categories flattened, `rating`, `width`, `height`, `byteSize = size`, `favorite = destination == "favorites"`, `albums = {albumName}` for album). Its file is hashed on the worker; sha256 must equal the manifest's, then it is copied into `tmp/` and promoted with `OriginalStore::promoteFile`, and `applyArchiveItem(db, item, true)` attaches it. A missing file or a sha256 mismatch is skipped and counted (`skipped`); nothing is fetched from Gelbooru. Emits `changed` for favorites, albums, items as `importArchive` does. In a safe workspace, posts not rated General are skipped and counted.

UI: Albums page tool row `Import download…` (quiet button before `Create album`) → `FolderDialog` → `ImportDownloadSheet` (`PbDialog` 480 px): title `Import “<name>”`, lines `1,204 posts`, `41 already in your library`, and `3 files are missing and are skipped` when > 0; destination `Favorites` or `Album` with an editable name (default the download's name); `Cancel` / `Import`. Done → toast `Imported 1,163 posts` (and `, 3 skipped`).

- [ ] **Step 1: Write the failing tests** in `tst_archiveimport.cpp`: `downloadFolderIntoAlbum` (a folder with 3 files and a manifest → album `blue_sky` with 3 items, each with a ready original whose sha256 matches), `downloadFolderMissingAndCorrupt` (one file missing, one with wrong bytes → imported 1, skipped 2), `downloadFolderTwiceMerges` (second import → `existing 3`, `imported 0`), `downloadFolderPreview` (counts), `downloadFolderRejectsBadManifest` (no manifest → `ok false`, error `This folder is not a Panbooru download`).
- [ ] **Step 2: Run** → fail.
- [ ] **Step 3: Implement** the service methods, controller methods, sheet and button.
- [ ] **Step 4: Run** → pass; full ctest green; `tools/dev/reload` → no QML errors.
- [ ] **Step 5: Commit** `git commit -m "Import: a Panbooru download folder into Favorites or an album"`.

### Task 11: Docs and final check

**Files:**
- Modify: `docs/features/search-downloads.md` (status line: implemented; record anything that changed while building, and the results of the **(verify)** items if they were checked)
- Modify: `docs/NATIVE-PLAN.md` (one line under the jobs section: search downloads exist, pointing at the feature doc), `docs/features/README.md` (row headline matches the doc)

- [ ] **Step 1:** `cmake --preset dev && cmake --build --preset dev && ctest --preset dev` → all pass.
- [ ] **Step 2:** `cmake --preset asan && cmake --build --preset asan && ctest --preset asan -R "searchdownload|filenametemplate|sidecars|downloadmanifest|downloadquery|archiveimport|tasks"` → all pass.
- [ ] **Step 3:** `tools/dev/reload` → exits 0.
- [ ] **Step 4:** Update the docs listed above.
- [ ] **Step 5: Commit** `git commit -m "Docs: search downloads implemented"`.
- [ ] **Step 6:** Tell the user what to check in the running app (sheet from a whole-query selection, sidebar and Saved entries, task card with Pause/Resume/Cancel, toast with Show, Import download on the Albums page), since only the running app shows it.
