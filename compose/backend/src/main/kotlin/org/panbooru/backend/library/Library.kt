package org.panbooru.backend.library

import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.asSharedFlow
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

    internal fun emit(kinds: Set<ChangeKind>, deltas: List<LibraryDelta> = emptyList()) {
        changeFlow.tryEmit(LibraryChange(kinds, deltas))
    }

    suspend fun addFavorite(src: SaveSource): LibraryResult<SaveResult> {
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
        return saved
    }

    /** Takes the favorite away into the open removal, which [undoRemoval] can bring back for a minute. */
    suspend fun removeFavorite(itemId: String): LibraryResult<Unit> {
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
        if (remoteId == null) return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Favorite was not found")
        emit(setOf(ChangeKind.Favorites, ChangeKind.Items), listOf(LibraryDelta.FavoriteRemoved(itemId, remoteId)))
        return LibraryResult.Ok(Unit)
    }

    /** The open removal's id, if its hold has not ended. */
    suspend fun currentRemoval(): String? {
        val now = clock()
        val (id, released) = db.write { c -> c.transaction { c.expireRemovals(now).let { c.openRemoval() to it } } }
        releaseFiles(paths.root, released)
        return id
    }

    /** Drops removals whose hold ended and deletes the files of items nothing references. */
    suspend fun expireRemovals() {
        val now = clock()
        val released = db.write { c -> c.transaction { c.expireRemovals(now) } }
        releaseFiles(paths.root, released)
    }

    /** Puts removal [id] back; NotFound when it is unknown or its hold ended. */
    suspend fun undoRemoval(id: String): LibraryResult<UndoResult> {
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
            ?: return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Removal can no longer be undone")
        val kinds = mutableSetOf(ChangeKind.Favorites, ChangeKind.Items)
        if (hadAlbums || result.albumId != null) kinds.add(ChangeKind.Albums)
        emit(kinds)
        return LibraryResult.Ok(result)
    }

    /** Remote id to item id for the favorites among [remoteIds] (the first 500 distinct ones are looked up). */
    suspend fun favoriteIds(remoteIds: List<String>): Map<String, String> {
        val ids = remoteIds.distinct().take(500)
        return db.read { c ->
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

    /** The cached category of each of [names]; "unknown" for tags never seen. */
    suspend fun cachedTagCategories(names: List<String>): Map<String, String> = db.read { c ->
        val out = LinkedHashMap<String, String>()
        for (name in names) out[name] = "unknown"
        for (tag in c.readCachedTags("gelbooru", names)) if (tag.category.isNotEmpty()) out[tag.name] = tag.category
        out
    }

    /** The whole favorites list for [query], in [sort] order (an unknown sort reads as "Date added"). */
    suspend fun favoritesPage(query: String, sort: String): CollectionPage {
        val order = collectionSort(sort)
        val result = db.read { c ->
            val found = c.searchItems(SearchSpec(SearchSpec.Scope.Favorites, query = query, sort = order))
            c.presentItems(found.rows) to found.explanation
        }
        return CollectionPage(result.first, query, query.isNotEmpty(), result.second, order)
    }

    /** Tags of the favorites that start with [pattern], most used first. */
    suspend fun favoriteSuggestions(pattern: String): List<TagSuggestion> =
        db.read { c -> c.suggestTags(SearchSpec.Scope.Favorites, null, pattern) }

    // ---- albums ----

    /** Called after [addAlbumItem] added a new membership (the cover worker hooks in here). */
    internal var onAlbumItemAdded: (albumId: String) -> Unit = {}

    /** Called after a manual cover was stored, with its four slots (the cover worker makes their previews). */
    internal var onManualCover: (table: CoverTable, id: String, slots: List<String?>) -> Unit = { _, _, _ -> }

    private fun <T> albumWrite(kinds: Set<ChangeKind>, result: LibraryResult<T>): LibraryResult<T> {
        if (result is LibraryResult.Ok) emit(kinds)
        return result
    }

    suspend fun listAlbums(): AlbumCollection = db.read { c -> c.listAlbumCollection(paths) }

    suspend fun albumPage(id: String, query: String, sort: String): LibraryResult<AlbumPage> {
        val order = collectionSort(sort)
        return db.read { c ->
            val album = c.readAlbum(paths, id) ?: return@read LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found")
            val found = c.searchItems(SearchSpec(SearchSpec.Scope.Album, albumId = id, query = query, sort = order))
            LibraryResult.Ok(AlbumPage(album, CollectionPage(c.presentItems(found.rows), query, query.isNotEmpty(), found.explanation, order)))
        }
    }

    /** Every post of the album in Date added order, for the cover editor. */
    suspend fun albumPosts(id: String): List<LibraryPost> = db.read { c ->
        c.presentItems(c.searchItems(SearchSpec(SearchSpec.Scope.Album, albumId = id)).rows)
    }

    suspend fun albumSuggestions(id: String, pattern: String): List<TagSuggestion> =
        db.read { c -> c.suggestTags(SearchSpec.Scope.Album, id, pattern) }

    /** (album id, item id) for each album holding the item, named by [itemId] or else by the source's [remoteId]. */
    suspend fun albumMemberships(itemId: String?, remoteId: String?): List<Pair<String, String>> =
        db.read { c -> c.albumMemberships(itemId, remoteId) }

    suspend fun createAlbum(name: String): LibraryResult<Album> {
        val now = clock()
        return albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.createAlbum(paths, name, now) } })
    }

    suspend fun renameAlbum(id: String, name: String): LibraryResult<Album> {
        val now = clock()
        return albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.renameAlbum(paths, id, name, now) } })
    }

    /** Pins the album at [position] (first when null), or unpins it; [keepOpen] leaves an unpinned album in the temporary list. */
    suspend fun pinAlbum(id: String, pinned: Boolean, position: Int?, keepOpen: Boolean): LibraryResult<AlbumSidebar> {
        val now = clock()
        return albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.pinAlbum(paths, id, pinned, position, keepOpen, now) } })
    }

    suspend fun openTemporaryAlbum(id: String): LibraryResult<AlbumSidebar> {
        val now = clock()
        return albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.openTemporaryAlbum(paths, id, now) } })
    }

    suspend fun closeTemporaryAlbum(id: String): LibraryResult<AlbumSidebar> =
        albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.closeTemporaryAlbum(paths, id) } })

    /** Sets the manual cover: four item ids (null = empty), all members of the album. */
    suspend fun setAlbumCover(id: String, slots: List<String?>): LibraryResult<Album> {
        val now = clock()
        val result = albumWrite(setOf(ChangeKind.Albums), db.write { c -> c.transaction { c.saveAlbumCover(paths, id, slots, now) } })
        if (result is LibraryResult.Ok) onManualCover(CoverTable.Albums, id, result.value.cover.faces.map { it?.itemId })
        return result
    }

    /** Deletes the album into the open removal; returns the removal's id for [undoRemoval]. */
    suspend fun deleteAlbum(id: String): LibraryResult<String> {
        val now = clock()
        val outcome = db.write { c -> c.transaction { c.deleteAlbum(id, now) } }
            ?: return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found")
        releaseFiles(paths.root, outcome.second)
        db.write { c -> c.releaseUnreferencedCoverPreviews(paths) }
        emit(setOf(ChangeKind.Albums, ChangeKind.Items))
        return LibraryResult.Ok(outcome.first)
    }

    suspend fun addAlbumItem(albumId: String, src: SaveSource): LibraryResult<SaveResult> {
        val now = clock()
        val (saved, remoteId) = db.write { c ->
            if (!c.albumExists(albumId)) return@write LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found") to ""
            when (src) {
                is SaveSource.Item -> c.transaction { c.addLibraryItemToAlbum(src.itemId, albumId, now) } to ""
                is SaveSource.Remote -> c.saveAlbumMembership(src.metadata, albumId, now) to src.metadata.remoteId
            }
        }
        if (saved !is LibraryResult.Ok) return saved
        val added = saved.value.added
        emit(
            setOf(ChangeKind.Albums, ChangeKind.Items, ChangeKind.Jobs),
            if (added) listOf(LibraryDelta.AlbumItemAdded(albumId, saved.value.itemId)) else emptyList(),
        )
        if (added) onAlbumItemAdded(albumId)
        return saved
    }

    /** Takes the item out of the album into the open removal, which [undoRemoval] can bring back for a minute. */
    suspend fun removeAlbumItem(albumId: String, itemId: String): LibraryResult<Unit> {
        val now = clock()
        val (removed, released) = db.write { c ->
            c.transaction {
                val expired = c.expireRemovals(now)
                val held = c.removeMembership(itemId, "album", albumId, now)
                if (held == null) false to expired else true to (expired + c.recordHold(listOf(held), now))
            }
        }
        releaseFiles(paths.root, released)
        if (!removed) return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album post was not found")
        emit(setOf(ChangeKind.Albums, ChangeKind.Items), listOf(LibraryDelta.AlbumItemRemoved(albumId, itemId)))
        return LibraryResult.Ok(Unit)
    }

    // ---- saved searches ----

    suspend fun listSavedSearches(q: String, type: String): LibraryResult<List<SavedSearch>> {
        if (type.isNotEmpty() && type !in SAVED_SEARCH_TYPES) {
            return LibraryResult.Failed(LibraryResult.Failed.Code.BadRequest, "Saved search type is invalid")
        }
        return LibraryResult.Ok(db.read { c -> c.listSavedSearches(paths, q, type) })
    }

    suspend fun getSavedSearch(id: String): LibraryResult<SavedSearch> =
        db.read { c -> c.readSavedSearch(paths, id) }?.let { LibraryResult.Ok(it) }
            ?: LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Saved search was not found")

    suspend fun matchSavedSearch(applied: AppliedSearch): SavedSearch? = db.read { c -> c.matchSavedSearch(paths, applied) }

    suspend fun createSavedSearch(applied: AppliedSearch, type: String, name: String?): LibraryResult<SavedSearch> {
        val now = clock()
        return albumWrite(setOf(ChangeKind.Saved), db.write { c -> c.transaction { c.createSavedSearch(paths, applied, type, name, now) } })
    }

    suspend fun updateSavedSearch(id: String, name: String?, type: String?): LibraryResult<SavedSearch> {
        val now = clock()
        return albumWrite(setOf(ChangeKind.Saved), db.write { c -> c.transaction { c.updateSavedSearch(paths, id, name, type, now) } })
    }

    suspend fun deleteSavedSearch(id: String): LibraryResult<Unit> {
        val removed = db.write { c -> c.transaction { c.deleteSavedSearch(paths, id) } }
        if (!removed) return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Saved search was not found")
        emit(setOf(ChangeKind.Saved))
        return LibraryResult.Ok(Unit)
    }

    suspend fun setSavedSearchCover(id: String, slots: List<String?>): LibraryResult<SavedSearch> {
        val now = clock()
        val result = albumWrite(setOf(ChangeKind.Saved), db.write { c -> c.transaction { c.saveSavedSearchCover(paths, id, slots, now) } })
        if (result is LibraryResult.Ok) onManualCover(CoverTable.SavedSearches, id, result.value.cover.faces.map { it?.itemId })
        return result
    }
}
