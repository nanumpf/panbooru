# Compose app, Milestone 2 (library) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The Compose app owns a library in the desktop app's SQLite schema. The user can favorite
posts, put them in albums and save searches, then browse and search them locally with the Gelbooru
syntax. Removals can be undone, and covers work as on desktop.

**Architecture:**
- A new `store` module owns the SQLite connection: the bundled driver, the Qt app's migrations
  copied word for word, one writer thread and one reader.
- Pure library logic moves into `core` as ports with vector tests: the local query, save hashing,
  collection sort, collection input and cover selection.
- `backend/library` ports the C++ library services as plain functions on a connection, behind one
  `Library` facade with suspend functions and a change flow.
- The app gains collection screens (Favorites, Albums, Album, Saved searches), a generalised
  gallery and viewer, an album picker, a cover editor and toasts with undo.

**Tech Stack:** As M1, plus `androidx.sqlite:sqlite-bundled` (with `sqlite-bundled-jvm` for host
tests if needed, see Task 1).

**Spec:** `docs/superpowers/specs/2026-12-08-compose-app-design.md` (approved), milestone 2. The
behavioural reference for each task is the C++ named in that task. `docs/library-shapes.md`
defines the item, album, saved-search and cover shapes.

## Global Constraints

- Everything in M1's Global Constraints still holds: package id, module boundaries, `SafeClient`
  only, no upstream URLs or API keys in UI code, redacted logging, the look, no "·" separator,
  vectors are never edited, the commit trailer.
- `store` has no Compose imports. Pure logic in `core` has no Android imports.
- **Schema:** the Qt app is now at **v7** (v6 and v7 added the blacklist tables and columns after
  the design doc said v1–v5). Copy all seven migrations byte for byte from
  `src/store/migrations.cpp`, including the leading newline of each raw string.
  - Each migration's checksum is the lowercase SHA-256 hex of its exact SQL text, stored in
    `schema_migrations (version, applied_at, checksum)` as Qt does.
  - Statements are split on `";\n"`, and each migration runs in its own transaction.
  - A database whose `max(version)` is newer than ours is refused with: `Library was written by a
    newer Panbooru (schema %1, this build knows %2).`
- Connection pragmas match `openConnection` in `src/store/dbthread.cpp`:
  - `foreign_keys = on`, `mmap_size = 268435456`, `cache_size = -32000`, `temp_store = memory`;
  - on the writer only: `journal_mode = wal`, `synchronous = normal`;
  - busy timeout 5000 ms.
- **Single writer:** SQL runs only on the store's writer thread or its reader thread, never on the
  main thread (the `DbThread` invariant).
- Data layout as on desktop, rooted at `context.filesDir`:
  - `library.sqlite`;
  - `originals/`;
  - `cover-previews/<itemId>.webp` (lossless WebP).
- New ids are lowercase UUIDs without braces (`UUID.randomUUID().toString()`), as `QUuid`
  `WithoutBraces` writes them.
- Rows written must be identical in shape to the Qt app's: the same columns set, the same
  snapshot JSON text, the same metadata hash. Saves also insert the `jobs` row of the original
  download (`dedup_key = "original:<itemId>"`, state `queued`). M3 runs those jobs; M2 only queues
  them.
- **Out of scope** (later milestones, not stubs):
  - running downloads, imports, export, backup and restore (M3);
  - safe mode, the tag blacklist, the filters sheet, quick album, selection and the selection bar
    (M4).
  Ported functions leave out the `safe` and blacklist parameters. M4 adds them.
- Removal hold: `kRemovalHoldMs = 60_000`. Album names: 1 to 80 characters after trimming. Saved
  search query and name: at most 2000 characters.

## Review Focus

1. **A library from a newer Panbooru** (for example a desktop library at schema v8 copied over).
   The app refuses to open it, shows the message, and never migrates or wipes it. Test: Task 1,
   `newerSchemaIsRefusedUntouched`.
2. **The same post saved twice**, the second time with a file URL that differs only in query or
   fragment. One item results (dedupe by metadata hash) and one original job. Test: Task 4,
   `resaveWithQueryStringDedupes`.
3. **Undo after the hold, or after a second removal.** Undo of an expired or replaced removal
   fails as NotFound, and the toast says "Could not undo". It never half-restores. Items that the
   replaced removal left orphaned are purged. Test: Task 4, `secondRemovalReplacesFirst` and
   `undoAfterHoldFails`.
4. **Library thumbnails after an app restart.** The Gelbooru client's in-memory URL map is empty
   then, so library media resolves from the stored snapshot URLs, never from that map. Test:
   Task 8, `itemMediaResolvesAfterRestart`.
5. **Deleting an album whose posts are also favorites or in other albums.** Those posts stay.
   Posts only in that album are purged when the hold ends. Undo brings the album back with its
   members, pin state and cover. Test: Task 6, `deleteAlbumKeepsSharedItemsAndUndoes`.

---

### Task 1: `store` module: bundled SQLite, migrations, writer and reader

**Files:**
- Create: `compose/store/build.gradle.kts` (Android library, namespace `org.panbooru.store`), and add `:store` to `compose/settings.gradle.kts`
- Create: `compose/store/src/main/kotlin/org/panbooru/store/Migrations.kt`, `Database.kt`, `Sql.kt`
- Test: `compose/store/src/test/kotlin/org/panbooru/store/MigrationsTest.kt`, `DatabaseTest.kt`
- Modify: `compose/gradle/libs.versions.toml` (`androidx.sqlite` bundled), `compose/backend/build.gradle.kts` (`api(project(":store"))`), `AGENTS.md` (Compose module list: add `store`)

**Interfaces:**
- Produces:
  - `data class Migration(val version: Int, val sql: String) { val checksum: String }`
  - `object Migrations { val all: List<Migration>; val latest: Int }`
  - `sealed interface OpenResult { data class Ok(val db: Database) : OpenResult; data class Failed(val message: String) : OpenResult }`
  - `class Database`:
    - `companion object { fun open(file: File): OpenResult }` creates, migrates and blocks; call it off the main thread;
    - `suspend fun <T> write(block: (SQLiteConnection) -> T): T` runs on the single writer thread;
    - `suspend fun <T> read(block: (SQLiteConnection) -> T): T` runs on the reader thread, sees every finished `write`, and must not write;
    - `fun close()`.
  - `Sql.kt` helpers on `SQLiteConnection`:
    - `exec(sql: String, vararg args: Any?)`;
    - `fun <T> query(sql: String, vararg args: Any?, row: (SQLiteStatement) -> T): List<T>`;
    - `fun <T> transaction(block: () -> T): T` (`BEGIN IMMEDIATE`, rolls back on throw);
    - `fun inChunks(ids: List<String>, size: Int = 500, block: (List<String>) -> Unit)` for `in (...)` lists.

- [ ] **Step 1: Write `MigrationsTest`.**
  - `matchesQtSource`: reads `../src/store/migrations.cpp` (through a Gradle property `qtSourceDir`, as `vectorsDir` works for `core`) and extracts every `kVn = R"SQL(...)SQL"` raw string. Asserts `Migrations.all.map { it.sql }` equals them exactly, in order, and `Migrations.latest == 7`.
  - `checksumIsSha256OfSql`: v1's checksum equals the SHA-256 hex of the extracted text.
- [ ] **Step 2: Write `DatabaseTest`** (host JVM, temp dir).
  - `freshDatabaseMigratesToLatest`: `schema_migrations` has versions 1..7 with their checksums, and the tables `saved_items`, `albums`, `blacklist_lists` and `remote_media` exist.
  - `reopenIsNoOp`: no new `schema_migrations` rows on reopen.
  - `newerSchemaIsRefusedUntouched`: insert version 8 into `schema_migrations`, close, reopen. `OpenResult.Failed` carries the exact message with 8 and 7. The file's bytes are unchanged.
  - `foreignKeysOn`: inserting `album_items` for a missing album throws.
  - `readSeesFinishedWrite`.
  - `writesAreSerialised`: 100 concurrent `write` increments of one counter row end at 100.
- [ ] **Step 3: Run** `cd compose && ./gradlew :store:testDebugUnitTest`. Expected: FAIL (classes missing).
- [ ] **Step 4: Implement** `Migrations.kt` (string constants copied from C++), `Database.kt` (two single-thread dispatchers, one connection each; the reader is opened read-only after migration) and `Sql.kt`. Host tests need native SQLite: if the Android artifact of `sqlite-bundled` cannot load on the host, add `sqlite-bundled-jvm` as `testImplementation` only and exclude the Android artifact from the unit-test classpath. The tests must run against real bundled SQLite either way.
- [ ] **Step 5: Run** the tests. Expected: PASS. `./gradlew :app:assembleDebug` still builds.
- [ ] **Step 6: Commit** "Compose app: store module with the shared migrations".

### Task 2: Pure library logic in `core`

**Files:**
- Create in `compose/core/src/main/kotlin/org/panbooru/core/library/`:
  - `LocalQuery.kt` (port of `src/backend/library/query.cpp`);
  - `SaveHash.kt` (`canonicalFileUrl`, `metadataHash`, `snapshotJson`, `validMetadata` from `itemstore.cpp`);
  - `CollectionSort.kt` (`src/core/collectionsort.cpp`);
  - `CollectionInput.kt` (`src/backend/library/collectioninput.cpp`);
  - `CoverSelect.kt` (pure part of `cover.cpp`).
- Test: `compose/core/src/test/kotlin/org/panbooru/core/library/LocalQueryTest.kt`, `SaveHashTest.kt`, `CollectionSortTest.kt`, `CollectionInputTest.kt`, `CoverSelectTest.kt`

**Interfaces:**
- Produces (package `org.panbooru.core.library`):
  - Ratings: `val RATING_ORDER: List<String>`, `fun compileRatingTags(selected: List<String>): String`, `fun ratingsOpen(selected: List<String>): Boolean`.
  - `fun splitQuery(q: String): List<String>`.
  - Explanations: `fun unsupportedExplanation(): String`, `fun malformedGroupExplanation(): String`, `fun malformedValueExplanation(term: String): String`.
  - Query types: `data class QueryTerm(name, negated, kind: QueryTerm.Kind, op: String, number: Double, text: String)`, `data class LocalQuery(val groups: List<List<QueryTerm>>, val explanation: String)`, `fun parseLocalQuery(q: String): LocalQuery`.
  - Matching: `data class MatchCandidate(tags: List<String>, rating: String, score: Double?, width: Double?, height: Double?, id: Double?, md5: String)`, `data class MatchOutcome(indexes: List<Int>, explanation: String)`, `fun matchSavedPosts(posts: List<MatchCandidate>, query: String, ratings: List<String>): MatchOutcome`, `fun md5FromFileUrl(url: String): String`.
  - JS text: `fun jsQuote(s: String): String`, `fun jsNumber(d: Double): String`.
  - Saving: `data class PostMetadata(source = "gelbooru", remoteId, tags: List<String>, width: Double, height: Double, fileUrl, previewUrl = "", rating = "", score: Double? = null, fileSize: Double? = null, postedAt: Double? = null)`, `const val HASH_VERSION = 1`, `fun canonicalFileUrl(url: String): String`, `fun metadataHash(m: PostMetadata): String`, `fun snapshotJson(m: PostMetadata): String`, `fun validMetadata(m: PostMetadata): Boolean`.
  - Sorting: `val COLLECTION_SORTS: List<String>`, `fun collectionSort(value: String?, fallback: String = "Date added"): String`, `fun collectionOrder(sort: String, timeColumn: String, seed: Double = 0.0): String`.
  - Collection input:
    - `data class AppliedSearch(query, rating: List<String>, media: List<String>, sort, postedFrom = "", postedTo = "")`;
    - `sealed interface AppliedParse { Ok(applied); Invalid(message) }`, `fun readAppliedSearch(body: JsonElement?): AppliedParse`;
    - `fun readStoredList(stored: String, allowed: List<String>): List<String>`;
    - `fun readSavedSearchType(value: JsonElement?, absent: Boolean): TypeParse` and `fun readSavedSearchName(value: JsonElement?, absent: Boolean): NameParse`;
    - `fun parseCoverSlots(input: JsonElement?): List<String?>?`;
    - `fun bookmarkLabel(type: String): String`;
    - the constants `QUERY_LIMIT = 2000`, `NAME_LIMIT = 2000`, `ALBUM_NAME_LIMIT = 80`.
  - Cover selection: `data class Rgb(r, g, b)`, `fun rgbDistance(a: Rgb, b: Rgb): Double`, `data class Scored(id, color: Rgb)`, `data class Support(id, distance)`, `data class CoverMatch(supports: List<Support>, stopped: Boolean)`, `fun selectSupports(primary: Rgb, others: List<Scored>): CoverMatch`, `const val BORDER_FRACTION = 0.08`, `const val STOP_DISTANCE = 30.0`.

- [ ] **Step 1: Write the vector tests** (one dynamic test per case):
  - `library.json`: `ratings` (`compileRatingTags`), `matches.cases` over `matches.posts` (indexes and explanation), `hashes` (`metadataHash`, and `canonicalFileUrl` where the case has it), `snapshots` (`snapshotJson` text equality; `nonFinite` cases drop the field);
  - `collectionsort.json`: `sorts`, `parse` (absent means `null`), `order`;
  - `cover.json`: `appliedCases`, `slotCases`, `typeCases`, `nameCases`, `labels`.
- [ ] **Step 2: Port the C++ cases of `tests/tst_localquery.cpp`** into `LocalQueryTest`: wildcards, the meta-tags `rating:`, `score:`, `width:`, `height:`, `id:` and `md5:`, OR groups (`{a ~ b}`, loose `~a ~b`, negated members), malformed groups and values, and unknown numbers never matching. Add `CoverSelectTest` from the pure cases in `tests/tst_cover.cpp`: stable order on ties, `stopped` with fewer than four images or every support within 30.
- [ ] **Step 3: Run** `./gradlew :core:test`. Expected: FAIL.
- [ ] **Step 4: Implement the ports.** `canonicalFileUrl` must reproduce WHATWG serialisation (as `new URL(x)` with query, fragment and userinfo cleared), not `java.net.URI.toString()`. The `hashes` vectors decide.
- [ ] **Step 5: Run** `./gradlew :core:test`. Expected: PASS, with every vector case run.
- [ ] **Step 6: Commit** "Compose app: library logic ports (local query, save hash, collection input, cover selection)".

### Task 3: `Library` facade, item saves and favorites

**Files:**
- Create in `compose/backend/src/main/kotlin/org/panbooru/backend/library/`:
  - `Library.kt` (facade);
  - `LibraryTypes.kt`;
  - `ItemStore.kt` (port of `itemstore.cpp`);
  - `ItemRows.kt` (`savedItemSelect`, `savedRowFromQuery` and `itemToPost`, from `itemjson.cpp`);
  - `Tags.kt` (port of `tags.cpp`).
- Modify: `compose/backend/src/main/kotlin/org/panbooru/backend/source/GelbooruClient.kt` (`internal fun metadataFor(post: Post): PostMetadata?` built from the post and its stored `PostUrls`; null when the URLs are unknown)
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/library/ItemStoreTest.kt`, `LibraryTestDb.kt` (opens a temp `Database` with a fixed clock)

**Interfaces:**
- Consumes: `Database`, `Sql.kt` (Task 1); `PostMetadata`, `metadataHash`, `snapshotJson`, `validMetadata` (Task 2).
- Produces:
  - `class LibraryPaths(val root: File) { val database; val originals; val coverPreviews }`.
  - `sealed interface LibraryResult<out T> { data class Ok<T>(val value: T); data class Failed(val code: Code, val message: String, val matchId: String? = null) { enum class Code { BadRequest, NotFound, Conflict } } }`.
  - `enum class ChangeKind { Favorites, Items, Albums, Saved, Jobs }`.
  - `sealed interface LibraryDelta { FavoriteAdded(itemId, remoteId); FavoriteRemoved(itemId, remoteId); AlbumItemAdded(albumId, itemId); AlbumItemRemoved(albumId, itemId) }`.
  - `data class LibraryChange(val kinds: Set<ChangeKind>, val deltas: List<LibraryDelta> = emptyList())`.
  - `sealed interface SaveSource { data class Remote(val metadata: PostMetadata); data class Item(val itemId: String) }`.
  - `data class SaveResult(itemId, membership: String, original: String, added: Boolean)`.
  - `data class TagRef(name, category)`; `enum class Availability { Ready, Queued, Unavailable }`.
  - `data class LibraryPost(id, remoteId, rating: String?, score: Double?, fileSize: Double?, postedAt: Double?, addedAt: Long?, tags: List<TagRef>, width: Int, height: Int, availability: Availability, isVideo: Boolean, mediaType: String)`. This is `itemToJson` as a Kotlin type, with no URLs.
  - `class Library(val db: Database, val paths: LibraryPaths, val clock: () -> Long = System::currentTimeMillis)` with:
    - `val changes: SharedFlow<LibraryChange>`;
    - `suspend fun addFavorite(src: SaveSource): LibraryResult<SaveResult>`;
    - `suspend fun removeFavorite(itemId: String): LibraryResult<Unit>` (undoable, Task 4);
    - `suspend fun favoriteIds(remoteIds: List<String>): Map<String, String>` (remoteId to itemId, at most 500 looked up);
    - `suspend fun cachedTagCategories(names: List<String>): Map<String, String>`.
  - Internal on `SQLiteConnection` (used by later tasks): `saveFavorite(m, now, favoritedAt = null, imported = false)`, `saveAlbumMembership(m, albumId, now)`, `ensureSavedItem(m, now)`, `metadataFromItem(itemId): PostMetadata?`, `refreshTagCategories(source, tags, now)`, `readCachedTags(source, names)`, `savedTagNames(source)`.

- [ ] **Step 1: Write `ItemStoreTest`** with cases from `tests/tst_libraryitems.cpp`:
  - `favoriteWritesQtRows`: one `saved_items` row (hash, `hash_version` 1), one `post_snapshots` row whose text equals `snapshotJson`, one `favorites` row, and one `jobs` row (`original:<id>`, `queued`, `file_url` canonical);
  - `resaveWithQueryStringDedupes`: same post with `?x=1#y` gives the same item id, still one job;
  - `invalidMetadataIsBadRequest`: no file URL, or width NaN;
  - `itemSourceReusesStoredSnapshot`;
  - `favoriteIdsMapsRemoteIds`;
  - `changeFlowEmitsFavoritesAndDelta`.
- [ ] **Step 2: Run** `./gradlew :backend:testDebugUnitTest --tests '*ItemStoreTest*'`. Expected: FAIL.
- [ ] **Step 3: Implement**, following `itemstore.cpp` statement by statement (enriching an older snapshot included) and `itemjson.cpp` for `LibraryPost` (availability from media and job state; `isVideo` and `mediaType` from the file URL's extension).
- [ ] **Step 4: Run** the tests. Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: library facade, saves and favorites".

### Task 4: Removals with undo

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/library/Removals.kt` (port of `removal.cpp` and `removeMemberships` in `itemstore.cpp`)
- Modify: `Library.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/library/RemovalsTest.kt`

**Interfaces:**
- Produces:
  - `const val REMOVAL_HOLD_MS = 60_000L`;
  - `data class UndoResult(val itemIds: List<String>, val albumId: String?)`;
  - `Library.currentRemoval(): String?`;
  - `Library.undoRemoval(id: String): LibraryResult<UndoResult>`;
  - `Library.expireRemovals()` (called on open and before each new removal);
  - internal `recordHold(entries: List<HeldMembership>, now, album: JsonObject? = null): List<String>`, `unretainedPaths(itemIds)`, `releaseFiles(root, paths)`.
  - Files are deleted after the transaction commits, never inside it.

- [ ] **Step 1: Write `RemovalsTest`** (cases from `tests/tst_searchundo.cpp` and `tst_libraryitems.cpp`):
  - `removeFavoriteThenUndoRestoresTimestamp`: `favorited_at` and `imported` come back unchanged;
  - `secondRemovalReplacesFirst`: the first id now fails, and an item that removal left orphaned is purged with its snapshot and job;
  - `undoAfterHoldFails`: clock plus 60 001 ms gives NotFound;
  - `purgeDeletesUnsharedMediaFile`: a file under `originals/` that is referenced only by the purged item is deleted, and a shared one is kept;
  - `releaseFilesIgnoresEscapes`: `../x` and absolute paths are left alone.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement.** **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: undoable removals".

### Task 5: Local search, suggestions and the Favorites page

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/library/Search.kt` (port of `search.cpp`)
- Modify: `Library.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/library/SearchVectorsTest.kt`

**Interfaces:**
- Produces:
  - `data class SearchSpec(scope: Scope, albumId: String? = null, query = "", ratings: List<String> = emptyList(), media: List<String> = emptyList(), sort = "Date added", seed: Long = 0, postedFromMs: Long? = null, postedToMs: Long? = null, excludeIds: List<String> = emptyList(), offset = 0, limit = -1) { enum class Scope { Favorites, Album } }`;
  - `data class SearchResult(rows: List<SavedRow>, total: Int, explanation: String)`;
  - internal `searchItems(spec)`, `countItems(scope, albumId)`, `suggestTags(scope, albumId, pattern): List<TagSuggestion>`;
  - `data class TagSuggestion(name, count: Int, category)`;
  - `data class CollectionPage(posts: List<LibraryPost>, query: String, searched: Boolean, explanation: String, sort: String)`;
  - `Library.favoritesPage(query: String, sort: String): CollectionPage`;
  - `Library.favoriteSuggestions(pattern: String): List<TagSuggestion>`.

- [ ] **Step 1: Write `SearchVectorsTest`.** It loads `library.json`'s `corpus` into a temp database with real rows (items, snapshots, favorites and album memberships with `addedAt`, `media_objects` and `jobs` from `mediaState` and `jobState`, `source_tags` from `categories`). Then one dynamic test per case:
  - `searches`: the posts equal the vector's posts field by field, plus `total` and `explanation`;
  - `suggestions`;
  - `orders`: ids in order for each sort and seed.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement**, following `search.cpp`. **Step 4: Run.** Expected: all 794 cases PASS.
- [ ] **Step 5: Commit** "Compose app: local library search".

### Task 6: Albums

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/library/Albums.kt` (port of `album.cpp`, the album half of `albumdeps.cpp`, and `albumservice.cpp` without the safe-mode branches)
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/library/CoverState.kt` (port of `coverstate.cpp`: `CoverColumns`, `presentCover`, `writeManualCover`, `knownItems`, `releaseUnreferencedCoverPreviews`)
- Modify: `Library.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/library/AlbumsTest.kt`

**Interfaces:**
- Produces:
  - Cover types:
    - `data class CoverFace(val itemId: String, val inLibrary: Boolean, val hasPreview: Boolean)`;
    - `data class Cover(val source: String, val saved: Boolean, val autoStopped: Boolean, val faces: List<CoverFace?>)`: four slots; with no cover set, the album's first items fill the faces, as `presentCover` does.
  - Album types:
    - `data class Album(id, name, createdAt: Long, updatedAt: Long, itemCount: Int, pinned: Boolean, pinOrder: Int?, temporaryOpen: Boolean, cover: Cover)`;
    - `data class AlbumSidebar(temporary: List<Album>, pinned: List<Album>)`;
    - `data class AlbumCollection(albums: List<Album>, sidebar: AlbumSidebar)`;
    - `data class AlbumPage(album: Album, page: CollectionPage)`.
  - `Library` methods:
    - `listAlbums(): AlbumCollection`;
    - `albumPage(id, query, sort): LibraryResult<AlbumPage>`;
    - `albumPosts(id): List<LibraryPost>` (Date added order, for the cover editor);
    - `albumSuggestions(id, pattern)`;
    - `albumMemberships(itemId: String?, remoteId: String?): List<Pair<String, String>>` (album id, item id);
    - `createAlbum(name): LibraryResult<Album>`;
    - `renameAlbum(id, name)`;
    - `pinAlbum(id, pinned, position: Int?, keepOpen: Boolean): LibraryResult<AlbumSidebar>`;
    - `openTemporaryAlbum(id)` and `closeTemporaryAlbum(id)`;
    - `setAlbumCover(id, slots: List<String?>): LibraryResult<Album>`;
    - `deleteAlbum(id): LibraryResult<String>` (returns the removal id; undoable through the v4 `removal_actions.album` column);
    - `addAlbumItem(albumId, src: SaveSource): LibraryResult<SaveResult>`;
    - `removeAlbumItem(albumId, itemId): LibraryResult<Unit>` (undoable).
  - After `addAlbumItem` adds a new membership, the facade calls `covers.refreshAlbum(albumId)` (Task 8).

- [ ] **Step 1: Write `AlbumsTest`** (cases from `tests/tst_albums.cpp` and `tst_collectionflow.cpp`):
  - `createRejectsBlankAndLongNames`: `""`, `"   "` and 81 characters give BadRequest; 80 is accepted and stored trimmed;
  - `pinOrderAndPosition`: pinning at position 0 puts the album first, and unpinning with `keepOpen` leaves it under `temporary`;
  - `manualCoverRequiresMembers`;
  - `removeAlbumItemUndo`;
  - `deleteAlbumKeepsSharedItemsAndUndoes`: an item that is also a favorite stays, an album-only item is purged after the hold, and undo before the hold restores the album row (pin, cover columns) and its memberships;
  - `addedAtOrdering`.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement.** **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: albums".

### Task 7: Saved searches

**Files:**
- Create: `compose/backend/src/main/kotlin/org/panbooru/backend/library/SavedSearches.kt` (port of `saved.cpp` and the saved-search half of `albumservice.cpp`)
- Modify: `Library.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/library/SavedSearchesTest.kt`

**Interfaces:**
- Consumes: `AppliedSearch`, `readSavedSearchType`, `readSavedSearchName` and `bookmarkLabel` (Task 2); `Cover` and `CoverState` (Task 6).
- Produces:
  - `data class SavedSearch(id, name, type: String, applied: AppliedSearch, cover: Cover, createdAt: Long, updatedAt: Long)`;
  - `Library` methods:
    - `listSavedSearches(q: String, type: String): LibraryResult<List<SavedSearch>>` (newest first);
    - `getSavedSearch(id)`;
    - `matchSavedSearch(applied): SavedSearch?`;
    - `createSavedSearch(applied, type: String, name: String?): LibraryResult<SavedSearch>` (Conflict with `matchId`);
    - `updateSavedSearch(id, name: String?, type: String?)`;
    - `deleteSavedSearch(id)`;
    - `setSavedSearchCover(id, slots: List<String?>)`.
  - The Explore query with no filters becomes `AppliedSearch(query, all ratings, all media, "Newest")`. Write that as `fun AppliedSearch.Companion.fromQuery(q: String)` in `core`.

- [ ] **Step 1: Write `SavedSearchesTest`:**
  - `createUsesQueryAsNameOrAllPosts`;
  - `duplicateAppliedIsConflictWithMatchId`;
  - `typeFilterAndNameFilter` (case-insensitive substring);
  - `renameAndRetype`, plus BadRequest when both are null;
  - `unknownTypeIsBadRequest`;
  - `storedListsRoundTripAsQtWritesThem`: the `rating` and `media` columns hold the same JSON text as a Qt-written row.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement.** **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: saved searches".

### Task 8: Library media, cover colours and previews, tag refresh

**Files:**
- Create in `compose/backend/src/main/kotlin/org/panbooru/backend/`:
  - `media/ItemMedia.kt`: `ItemMediaKey` and `CoverPreviewKey`, the Coil fetchers and keyers, registered by `addPanbooruMedia`;
  - `library/CoverWorker.kt` (port of `coverworker.cpp`);
  - `library/CoverImage.kt` (`sampleBorderColor`, `makePreview` and `writeCoverPreview`, with `BitmapFactory`/`ImageDecoder`, EXIF, the 16 777 216-pixel limit, and a 96 px fit-inside preview);
  - `library/TagRefresh.kt` (port of `tagrefresh.cpp`).
- Modify: `source/Source.kt` and `GelbooruClient.kt` (`suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>>`, Gelbooru `s=tag&q=index&names=`, chunks of 100), `media/MediaFetcher.kt`, `Library.kt`
- Test: `compose/backend/src/test/kotlin/org/panbooru/backend/media/ItemMediaTest.kt`, `library/CoverImageTest.kt`, `library/CoverWorkerTest.kt`, `library/TagRefreshTest.kt`

**Interfaces:**
- Produces:
  - `data class ItemMediaKey(val itemId: String, val variant: MediaKey.Variant)`. It resolves in this order:
    1. a ready original under `originals/` (`media_objects.relative_path`), rendered through the M1 recipes;
    2. otherwise the snapshot's `previewUrl` (Preview) or `fileUrl` (Sample and File), fetched through `SafeClient` with the media headers.
    Derivatives are cached as `item:<itemId>`.
  - `data class CoverPreviewKey(val itemId: String)` reads `cover-previews/<itemId>.webp`.
  - `class CoverWorker(library: Library, images: CoverImages)`:
    - `fun refreshAlbum(albumId: String)`;
    - `fun refreshSavedSearch(id: String, results: List<CoverCandidate>)`;
    - `fun persistManualPreviews(table: CoverTable, id: String, slots: List<String?>)`;
    - `val idle: StateFlow<Boolean>`.
    Work for one key runs in order; different keys run side by side.
  - `interface CoverImages { suspend fun item(itemId: String): File?; suspend fun remote(key: MediaKey): File? }`, implemented over `MediaFiles`.
  - `data class CoverCandidate(val id: String, val key: MediaKey)`.
  - `fun refreshSavedTags(library: Library, source: Source)`: fire and forget, one pass at a time, skipped without credentials.

- [ ] **Step 1: Write the tests:**
  - `CoverImageTest` (Robolectric): `cover.json` `samples` (each PNG gives `color`) and `matchCases` (supports and `stopped`);
  - `ItemMediaTest`: `itemMediaResolvesAfterRestart` (a fresh `GelbooruClient` with an empty URL map still loads an item's preview from the snapshot through a MockWebServer allowed by a test policy); `readyOriginalWinsOverRemote`; `unknownItemFails` without any request;
  - `CoverWorkerTest`: an automatic album cover gets updated supports; manual and stopped covers stay put; two refreshes of the same album serialise;
  - `TagRefreshTest`: only stale names are requested, and failures keep the old categories.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement.** **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: library media, covers and tag refresh".

### Task 9: App: library wiring, generalised gallery and viewer, favorites and album picker

**Files:**
- Modify: `compose/app/src/main/kotlin/org/panbooru/app/Backend.kt` (opens the `Database` off the main thread at startup, builds `Library` and `CoverWorker`; `libraryState: StateFlow<LibraryState>` (`Opening`, `Ready`, `Failed(message)`))
- Create: `app/.../gallery/GalleryItem.kt` (`data class GalleryItem(key: String, remoteId: String, width: Int, height: Int, thumb: Any, full: Any, isVideo: Boolean, favorite: Boolean)`, where `thumb` and `full` are a `MediaKey` or an `ItemMediaKey`)
- Create: `app/.../gallery/PostList.kt` (`interface PostList { val items: StateFlow<List<GalleryItem>>; fun loadMore(); fun tagsOf(index: Int): List<TagRef>; fun infoOf(index: Int): PostInfo }`)
- Modify: `explore/Gallery.kt`, `explore/Tile.kt` (a filled heart on favorited tiles, as `GalleryTile.qml` does outside Favorites), `explore/ExploreViewModel.kt` (implements `PostList`, looks up favorites through `favoriteIds`, follows `library.changes`), `viewer/ViewerScreen.kt` and `viewer/InfoSheet.kt` (take a `PostList`)
- Create: `app/.../library/AlbumPicker.kt` (a bottom sheet: album search, a list showing membership, "Create album" inline; empty states "No albums yet" and "No results")
- Create: `app/.../shell/Toaster.kt` (`class Toaster { fun show(text: String, action: ToastAction? = null) }`, `data class ToastAction(label: String, run: suspend () -> Unit)`, `LocalToaster`, a pill above the bottom bar for 5 s, or the remaining hold time when it has Undo)
- Modify: `shell/Navigator.kt` (`Screen.Viewer(index: Int, list: ListId)`; `sealed interface ListId { Explore; Favorites; Album(id) }`)
- Test: `compose/app/src/test/kotlin/org/panbooru/app/ViewerLibraryTest.kt`, plus updates to `ViewerTest.kt` and `ExploreViewModelTest.kt`

**Interfaces:**
- Consumes: `Library` (Tasks 3 to 7) and `ItemMediaKey` (Task 8).
- Produces: `GalleryItem`, `PostList`, `ListId`, `Toaster`, and `AlbumPicker(post: SaveSource, onDismiss)`. Tasks 10 and 11 use these.
- The viewer chrome gains:
  - **Favorite** (heart), which toggles. Removing shows the toast "Removed from Favorites" with Undo.
  - **Add to album**, which opens `AlbumPicker`. Adding shows "Added to <album>".
  - Their failures show the desktop strings ("Post could not be removed").
- When the library failed to open, library actions show its message instead of the buttons.

- [ ] **Step 1: Write the tests:**
  - `ViewerLibraryTest` (Robolectric Compose): favoriting in the viewer writes a favorite and fills the heart; unfavoriting shows Undo, and Undo restores; the album picker creates an album and adds the post;
  - `ExploreViewModelTest.favoritesMarkedAfterLookup`;
  - `ViewerTest` still passes over Explore.
- [ ] **Step 2: Run** `./gradlew :app:testDebugUnitTest`. Expected: FAIL.
- [ ] **Step 3: Implement.** Explore saves through `gelbooru.metadataFor(post)`. When it returns null (URLs unknown), the toast says the post could not be saved.
- [ ] **Step 4: Run** the tests. Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: favorites and albums from the viewer".

### Task 10: App: drawer sections and the collection screens

**Files:**
- Modify: `shell/Shell.kt` (drawer):
  - entries "New search" (Explore), "Favorites", "Albums", "Saved searches", "Settings";
  - an "ALBUMS" section listing the pinned albums, then the temporary ones (each temporary one with a close button);
  - choosing an entry navigates and closes the drawer.
- Modify: `shell/Navigator.kt` (`Screen.Favorites`, `Screen.Albums`, `Screen.Album(id)`, `Screen.SavedSearches`)
- Create in `app/.../library/`:
  - `CollectionScreen.kt`, shared by Favorites and Album: a search field with local suggestions coloured by tag category; a sort menu over `COLLECTION_SORTS`; the gallery; the explanation text instead of results; empty states "No favorites yet" and "No matching images.";
  - `CollectionViewModel.kt` (implements `PostList`, reloads on `library.changes`);
  - `AlbumsScreen.kt`: a two-column grid of album cards with the cover fan (four squircle faces; non-library faces use `CoverPreviewKey`; empty slots are blank); "Create album"; long-press menu with Rename, Pin/Unpin, Edit cover, Delete album (confirm "Delete this album?" with the desktop body text; the toast "Album deleted" offers Undo);
  - `CoverFan.kt`.
- Test: `compose/app/src/test/kotlin/org/panbooru/app/library/CollectionScreensTest.kt`

**Interfaces:**
- Consumes: `PostList`, `ListId`, `Toaster` (Task 9); the `Library` album and favorites methods.
- Produces: `CoverFan(cover: Cover, modifier)` and `CoverEditor(target: CoverTarget, onDone)` (`sealed interface CoverTarget { Album(id); Saved(id) }`). The editor is a full-screen sheet: four slots, primary first; candidates are the album's posts (`albumPosts`) or, for a saved search, the posts of a fresh run of its query; Save calls `setAlbumCover` or `setSavedSearchCover`.
- An album's own screen is `CollectionScreen` with a top bar: back, the name (rename inline), and ⋮ with Pin or Unpin, Edit cover and Delete album. Back from the album returns to where it was opened from.

- [ ] **Step 1: Write `CollectionScreensTest`:**
  - Favorites lists the saved posts and a local query filters them; an unsupported query (`sort:score`) shows the explanation;
  - creating, renaming, pinning (it appears in the drawer) and deleting an album, with Undo bringing it back;
  - the cover editor saves a manual cover.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement.** **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: favorites and albums screens".

### Task 11: App: saved searches

**Files:**
- Modify: `explore/SearchBar.kt` and `explore/ExploreScreen.kt`. A bookmark button beside the field: outlined when the applied search is not saved, filled when `matchSavedSearch` finds it. Tapping an unsaved search saves it, and the toast reads "Saved search". Tapping a saved one opens a small menu: Rename, Change type (Search, Artist, Character), Delete.
- Create: `app/.../library/SavedSearchesScreen.kt`:
  - a list of cards (cover fan, name, `bookmarkLabel` type, the query);
  - a name filter field ("Search saved searches…") and a type filter (All, Search, Artist, Character);
  - a long-press menu with Rename, Change type, Edit cover and Delete (confirm "Delete this saved search?");
  - the empty state "No saved searches yet" with its hint text.
- Modify: `ExploreViewModel.kt` (`openSaved(s: SavedSearch)` applies the query; after the first page it calls `covers.refreshSavedSearch(id, first results as CoverCandidate)`)
- Test: `compose/app/src/test/kotlin/org/panbooru/app/library/SavedSearchesTest.kt`

- [ ] **Step 1: Write `SavedSearchesTest`:**
  - saving from Explore fills the bookmark;
  - saving the same search twice does not duplicate it (Conflict leads to the filled state);
  - opening a saved search runs its query in Explore;
  - the type filter and the name filter work;
  - deleting removes the card.
- [ ] **Step 2: Run.** Expected: FAIL. **Step 3: Implement.** **Step 4: Run.** Expected: PASS.
- [ ] **Step 5: Commit** "Compose app: saved searches".

### Task 12: Device check and docs

**Files:**
- Modify: `AGENTS.md` (Compose section: the `store` module; the library lives in `filesDir`), `docs/superpowers/specs/2026-12-08-compose-app-design.md` (milestone 2 notes: schema v7, and what moved to M4)

- [ ] **Step 1: Run the full suite:** `cd compose && ./gradlew :core:test :store:testDebugUnitTest :backend:testDebugUnitTest :app:testDebugUnitTest :app:assembleDebug`. Expected: BUILD SUCCESSFUL.
- [ ] **Step 2: On the Pixel (or the emulator):**
  - favorite three posts and put two in a new album;
  - kill the app (`adb shell am force-stop org.panbooru.compose`) and reopen it: the favorites, the album, its cover and the thumbnails are all there;
  - unfavorite one and Undo it;
  - save a search, reopen it from the drawer;
  - pin the album.
- [ ] **Step 3: Schema check:** `adb exec-out run-as org.panbooru.compose cat files/library.sqlite > compose/build/lib.sqlite`, then `sqlite3 compose/build/lib.sqlite 'select version, checksum from schema_migrations'`. The checksums equal those in a desktop `library.sqlite`.
- [ ] **Step 4: Commit** "Compose app: milestone 2 docs".
