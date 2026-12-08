package org.panbooru.backend.library

import androidx.sqlite.SQLiteException
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.asSharedFlow
import org.panbooru.backend.Log
import org.panbooru.core.library.AppliedSearch
import org.panbooru.core.library.SAVED_SEARCH_TYPES
import org.panbooru.core.library.collectionSort
import org.panbooru.store.Database
import org.panbooru.store.exec
import org.panbooru.store.inChunks
import org.panbooru.store.query
import org.panbooru.store.transaction
import java.util.concurrent.atomic.AtomicBoolean

/**
 * The library as the UI sees it: saves, memberships and lookups over [db]. SQL runs on the
 * database's own threads; [changes] says what a write touched.
 *
 * Nothing here throws an SQLite error (a full disk, an I/O error, a corrupt page): a write, and a
 * read that fills a screen (a list, a page, one saved search), answers [LibraryResult.Failed] with
 * [LibraryResult.Failed.Code.Internal] and the message the UI shows ([READ_FAILED] for those
 * reads); a lookup behind a screen (hearts, suggestions, memberships) answers an empty value.
 * Either way the error's class name and SQLite result code are logged, never its message.
 */
class Library(
    val db: Database,
    val paths: LibraryPaths,
    val clock: () -> Long = System::currentTimeMillis,
) {
    private val changeFlow = MutableSharedFlow<LibraryChange>(extraBufferCapacity = 64)
    val changes: SharedFlow<LibraryChange> = changeFlow.asSharedFlow()

    /** A [refreshSavedTags] pass is running. */
    internal val tagRefreshRunning = AtomicBoolean(false)

    /** Runs [block]; an SQLite error is logged (class name only) and answers [fallback]. */
    private suspend inline fun <T> orElse(fallback: () -> T, block: () -> T): T = try {
        block()
    } catch (e: Exception) {
        if (!isSqliteError(e)) throw e
        Log.redacted("panbooru", "Library error: ${e.javaClass.simpleName}${sqliteCode(e)?.let { " (code $it)" }.orEmpty()}")
        fallback()
    }

    /** [orElse] for a write: an SQLite error is an Internal failure saying [message]. */
    private suspend inline fun <T> failing(message: String, block: () -> LibraryResult<T>): LibraryResult<T> =
        orElse({ LibraryResult.Failed(LibraryResult.Failed.Code.Internal, message) }, block)

    internal fun emit(kinds: Set<ChangeKind>, deltas: List<LibraryDelta> = emptyList()) {
        changeFlow.tryEmit(LibraryChange(kinds, deltas))
    }

    suspend fun addFavorite(src: SaveSource): LibraryResult<SaveResult> = failing("Favorites could not be updated.") {
        val now = clock()
        val (saved, remoteId) = db.write { c ->
            val metadata = when (src) {
                is SaveSource.Remote -> src.metadata
                is SaveSource.Item -> c.metadataFromItem(src.itemId)
            }
            if (metadata == null) {
                LibraryResult.Failed(LibraryResult.Failed.Code.BadRequest, "Post metadata is invalid") to ""
            } else {
                c.saveFavorite(metadata, now) to metadata.remoteId
            }
        }
        if (saved is LibraryResult.Ok) {
            emit(
                setOf(ChangeKind.Favorites, ChangeKind.Items, ChangeKind.Jobs),
                listOf(LibraryDelta.FavoriteAdded(saved.value.itemId, remoteId)),
            )
        }
        saved
    }

    /** Takes the favorite away into the open removal, which [undoRemoval] can bring back for a minute. */
    suspend fun removeFavorite(itemId: String): LibraryResult<Unit> = failing("Post could not be removed") {
        val now = clock()
        val (remoteId, released) = db.write { c ->
            c.transaction {
                val remote = c.query("select remote_id from saved_items where id = ?", itemId) { it.getText(0) }.firstOrNull()
                val expired = c.expireRemovals(now)
                val held = c.removeMembership(itemId, "favorite", "", now)
                if (held == null) {
                    null to expired
                } else {
                    remote to (expired + c.recordHold(listOf(held), now))
                }
            }
        }
        releaseFiles(paths.root, released)
        if (remoteId == null) return@failing LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Favorite was not found")
        emit(setOf(ChangeKind.Favorites, ChangeKind.Items), listOf(LibraryDelta.FavoriteRemoved(itemId, remoteId)))
        LibraryResult.Ok(Unit)
    }

    /** The open removal's id, if its hold has not ended. */
    suspend fun currentRemoval(): String? = orElse({ null }) {
        val now = clock()
        val (id, released) = db.write { c -> c.transaction { c.expireRemovals(now).let { c.openRemoval() to it } } }
        releaseFiles(paths.root, released)
        id
    }

    /** Drops removals whose hold ended and deletes the files of items nothing references. */
    suspend fun expireRemovals() = orElse({}) {
        val now = clock()
        val released = db.write { c -> c.transaction { c.expireRemovals(now) } }
        releaseFiles(paths.root, released)
    }

    /** Puts removal [id] back; NotFound when it is unknown or its hold ended. */
    suspend fun undoRemoval(id: String): LibraryResult<UndoResult> = failing("Could not undo") {
        val now = clock()
        val outcome = db.write { c ->
            c.transaction {
                val hadAlbumMemberships =
                    c.query("select 1 from removal_memberships where action_id = ? and kind = 'album'", id) { 1 }.isNotEmpty()
                c.undoRemoval(id, now) to hadAlbumMemberships
            }
        }
        val (undo, hadAlbums) = outcome
        releaseFiles(paths.root, undo.releasedPaths)
        val result = undo.result
            ?: return@failing LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Removal can no longer be undone")
        val kinds = mutableSetOf(ChangeKind.Favorites, ChangeKind.Items)
        if (hadAlbums || result.albumId != null) kinds.add(ChangeKind.Albums)
        emit(kinds)
        LibraryResult.Ok(result)
    }

    /** Remote id to item id for the favorites among [remoteIds] (the first 500 distinct ones are looked up). */
    suspend fun favoriteIds(remoteIds: List<String>): Map<String, String> {
        val ids = remoteIds.distinct().take(500)
        return orElse({ emptyMap() }) {
            db.read { c ->
                val out = LinkedHashMap<String, String>()
                inChunks(ids, 200) { chunk ->
                    c.query(
                        "select saved_items.remote_id, saved_items.id from favorites " +
                            "join saved_items on saved_items.id = favorites.item_id " +
                            "where saved_items.source = 'gelbooru' and saved_items.remote_id in (${chunk.joinToString(",") { "?" }})",
                        *chunk.toTypedArray(),
                    ) { it.getText(0) to it.getText(1) }.forEach { (remote, item) -> out[remote] = item }
                }
                out
            }
        }
    }

    /** The cached category of each of [names]; "unknown" for tags never seen. */
    suspend fun cachedTagCategories(names: List<String>): Map<String, String> = orElse({ names.associateWith { "unknown" } }) {
        db.read { c ->
            val out = LinkedHashMap<String, String>()
            for (name in names) out[name] = "unknown"
            for (tag in c.readCachedTags("gelbooru", names)) if (tag.category.isNotEmpty()) out[tag.name] = tag.category
            out
        }
    }

    /** The whole favorites list for [query], in [sort] order (an unknown sort reads as "Date added"). */
    suspend fun favoritesPage(query: String, sort: String): LibraryResult<CollectionPage> {
        val order = collectionSort(sort)
        return failing(READ_FAILED) {
            db.read { c ->
                val found = c.searchItems(SearchSpec(SearchSpec.Scope.Favorites, query = query, sort = order))
                LibraryResult.Ok(CollectionPage(c.presentItems(found.rows), query, query.isNotEmpty(), found.explanation, order))
            }
        }
    }

    /** Tags of the favorites that start with [pattern], most used first. */
    suspend fun favoriteSuggestions(pattern: String): List<TagSuggestion> =
        orElse({ emptyList() }) { db.read { c -> c.suggestTags(SearchSpec.Scope.Favorites, null, pattern) } }

    // ---- albums ----

    /** Called after [addAlbumItem] added a new membership (the cover worker hooks in here). */
    internal var onAlbumItemAdded: (albumId: String) -> Unit = {}

    /** Called after a manual cover was stored, with its four slots (the cover worker makes their previews). */
    internal var onManualCover: (table: CoverTable, id: String, slots: List<String?>) -> Unit = { _, _, _ -> }

    private fun <T> albumWrite(kinds: Set<ChangeKind>, result: LibraryResult<T>): LibraryResult<T> {
        if (result is LibraryResult.Ok) emit(kinds)
        return result
    }

    suspend fun listAlbums(): LibraryResult<AlbumCollection> =
        failing(READ_FAILED) { LibraryResult.Ok(db.read { c -> c.listAlbumCollection(paths) }) }

    suspend fun albumPage(id: String, query: String, sort: String): LibraryResult<AlbumPage> {
        val order = collectionSort(sort)
        return failing(READ_FAILED) {
            db.read { c ->
                val album = c.readAlbum(paths, id) ?: return@read LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found")
                val found = c.searchItems(SearchSpec(SearchSpec.Scope.Album, albumId = id, query = query, sort = order))
                LibraryResult.Ok(AlbumPage(album, CollectionPage(c.presentItems(found.rows), query, query.isNotEmpty(), found.explanation, order)))
            }
        }
    }

    /** Every post of the album in Date added order, for the cover editor. */
    suspend fun albumPosts(id: String): List<LibraryPost> = orElse({ emptyList() }) {
        db.read { c -> c.presentItems(c.searchItems(SearchSpec(SearchSpec.Scope.Album, albumId = id)).rows) }
    }

    suspend fun albumSuggestions(id: String, pattern: String): List<TagSuggestion> =
        orElse({ emptyList() }) { db.read { c -> c.suggestTags(SearchSpec.Scope.Album, id, pattern) } }

    /** (album id, item id) for each album holding the item, named by [itemId] or else by the source's [remoteId]. */
    suspend fun albumMemberships(itemId: String?, remoteId: String?): List<Pair<String, String>> =
        orElse({ emptyList() }) { db.read { c -> c.albumMemberships(itemId, remoteId) } }

    suspend fun createAlbum(name: String): LibraryResult<Album> = failing("Album could not be created") {
        val now = clock()
        albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.createAlbum(paths, name, now) } })
    }

    suspend fun renameAlbum(id: String, name: String): LibraryResult<Album> = failing("Album could not be renamed") {
        val now = clock()
        albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.renameAlbum(paths, id, name, now) } })
    }

    /** Pins the album at [position] (first when null), or unpins it; [keepOpen] leaves an unpinned album in the temporary list. */
    suspend fun pinAlbum(id: String, pinned: Boolean, position: Int?, keepOpen: Boolean): LibraryResult<AlbumSidebar> =
        failing(ALBUM_UPDATE) {
            val now = clock()
            albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.pinAlbum(paths, id, pinned, position, keepOpen, now) } })
    }

    suspend fun openTemporaryAlbum(id: String): LibraryResult<AlbumSidebar> = failing(ALBUM_UPDATE) {
        val now = clock()
        albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.openTemporaryAlbum(paths, id, now) } })
    }

    suspend fun closeTemporaryAlbum(id: String): LibraryResult<AlbumSidebar> = failing(ALBUM_UPDATE) {
        albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.closeTemporaryAlbum(paths, id) } })
    }

    /** Sets the manual cover: four item ids (null = empty), all members of the album. */
    suspend fun setAlbumCover(id: String, slots: List<String?>): LibraryResult<Album> = failing(COVER_SAVE) {
        val now = clock()
        val result = albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.saveAlbumCover(paths, id, slots, now) } })
        if (result is LibraryResult.Ok) onManualCover(CoverTable.Albums, id, result.value.cover.faces.map { it?.itemId })
        result
    }

    /** Deletes the album into the open removal; returns the removal's id for [undoRemoval]. */
    suspend fun deleteAlbum(id: String): LibraryResult<String> {
        val now = clock()
        val outcome = failing("Album could not be deleted") {
            db.write { c -> c.transaction { c.deleteAlbum(id, now) } }?.let { LibraryResult.Ok(it) }
                ?: LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found")
        }
        if (outcome !is LibraryResult.Ok) return outcome as LibraryResult.Failed
        releaseFiles(paths.root, outcome.value.second)
        sweepCoverPreviews()
        emit(setOf(ChangeKind.Albums, ChangeKind.Items))
        return LibraryResult.Ok(outcome.value.first)
    }

    /** Deletes preview files no cover references; run after the write that dropped them has committed. */
    private suspend fun sweepCoverPreviews() = orElse({}) { db.write { c -> c.releaseUnreferencedCoverPreviews(paths) } }

    suspend fun addAlbumItem(albumId: String, src: SaveSource): LibraryResult<SaveResult> = failing(ALBUM_UPDATE) {
        val now = clock()
        val (saved, remoteId) = db.write { c ->
            if (!c.albumExists(albumId)) return@write LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found") to ""
            when (src) {
                is SaveSource.Item -> c.transaction { c.addLibraryItemToAlbum(src.itemId, albumId, now) } to ""
                is SaveSource.Remote -> c.saveAlbumMembership(src.metadata, albumId, now) to src.metadata.remoteId
            }
        }
        if (saved !is LibraryResult.Ok) return@failing saved
        val added = saved.value.added
        emit(
            setOf(ChangeKind.Albums, ChangeKind.Items, ChangeKind.Jobs),
            if (added) listOf(LibraryDelta.AlbumItemAdded(albumId, saved.value.itemId)) else emptyList(),
        )
        if (added) onAlbumItemAdded(albumId)
        saved
    }

    /** Takes the item out of the album into the open removal, which [undoRemoval] can bring back for a minute. */
    suspend fun removeAlbumItem(albumId: String, itemId: String): LibraryResult<Unit> = failing(ALBUM_UPDATE) {
        val now = clock()
        val (removed, released) = db.write { c ->
            c.transaction {
                val expired = c.expireRemovals(now)
                val held = c.removeMembership(itemId, "album", albumId, now)
                if (held == null) false to expired else true to (expired + c.recordHold(listOf(held), now))
            }
        }
        releaseFiles(paths.root, released)
        if (!removed) return@failing LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album post was not found")
        emit(setOf(ChangeKind.Albums, ChangeKind.Items), listOf(LibraryDelta.AlbumItemRemoved(albumId, itemId)))
        LibraryResult.Ok(Unit)
    }

    // ---- saved searches ----

    suspend fun listSavedSearches(q: String, type: String): LibraryResult<List<SavedSearch>> {
        if (type.isNotEmpty() && type !in SAVED_SEARCH_TYPES) {
            return LibraryResult.Failed(LibraryResult.Failed.Code.BadRequest, "Saved search type is invalid")
        }
        return failing(READ_FAILED) { LibraryResult.Ok(db.read { c -> c.listSavedSearches(paths, q, type) }) }
    }

    suspend fun getSavedSearch(id: String): LibraryResult<SavedSearch> = failing(READ_FAILED) {
        db.read { c -> c.readSavedSearch(paths, id) }?.let { LibraryResult.Ok(it) }
            ?: LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Saved search was not found")
    }

    suspend fun matchSavedSearch(applied: AppliedSearch): SavedSearch? =
        orElse({ null }) { db.read { c -> c.matchSavedSearch(paths, applied) } }

    suspend fun createSavedSearch(applied: AppliedSearch, type: String, name: String?): LibraryResult<SavedSearch> =
        failing("Search could not be saved") {
            val now = clock()
            albumWrite(setOf(ChangeKind.Saved), db.write { c -> c.transaction { c.createSavedSearch(paths, applied, type, name, now) } })
    }

    suspend fun updateSavedSearch(id: String, name: String?, type: String?): LibraryResult<SavedSearch> =
        failing("Saved search could not be updated") {
            val now = clock()
            albumWrite(setOf(ChangeKind.Saved), db.write { c -> c.transaction { c.updateSavedSearch(paths, id, name, type, now) } })
    }

    suspend fun deleteSavedSearch(id: String): LibraryResult<Unit> {
        val removed = failing("Saved search could not be deleted") {
            LibraryResult.Ok(db.write { c -> c.transaction { c.deleteSavedSearch(id) } })
        }
        if (removed !is LibraryResult.Ok) return removed as LibraryResult.Failed
        if (!removed.value) return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Saved search was not found")
        // After the delete has committed, as deleteAlbum does: no files go while the transaction is open.
        sweepCoverPreviews()
        emit(setOf(ChangeKind.Saved))
        return LibraryResult.Ok(Unit)
    }

    suspend fun setSavedSearchCover(id: String, slots: List<String?>): LibraryResult<SavedSearch> = failing(COVER_SAVE) {
        val now = clock()
        val result = albumWrite(setOf(ChangeKind.Saved), db.write { c -> c.transaction { c.saveSavedSearchCover(paths, id, slots, now) } })
        if (result is LibraryResult.Ok) onManualCover(CoverTable.SavedSearches, id, result.value.cover.faces.map { it?.itemId })
        result
    }
}

/** What a screen shows when the library could not be read: not an empty state, which would look like the library is gone. */
const val READ_FAILED = "The library could not be read"

private const val ALBUM_UPDATE = "Album could not be updated"
private const val COVER_SAVE = "Cover could not be saved"

/**
 * True for an error of the SQLite engine. On Android `androidx.sqlite.SQLiteException` is
 * `android.database.SQLException`; host tests load the JVM driver, whose exception is a class of
 * that name instead.
 */
internal fun isSqliteError(e: Throwable): Boolean =
    e is SQLiteException || e.javaClass.name == "androidx.sqlite.SQLiteException"

/**
 * The SQLite result code of [e], or null. The bundled driver puts it at the start of the
 * message ("Error code: 1, message: ..."); only the number is taken, never the rest.
 */
internal fun sqliteCode(e: Throwable): Int? =
    e.message?.let { Regex("^Error code: (-?\\d+)").find(it) }?.groupValues?.get(1)?.toIntOrNull()
