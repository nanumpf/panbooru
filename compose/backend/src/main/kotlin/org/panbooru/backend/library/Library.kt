package org.panbooru.backend.library

import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.asSharedFlow
import org.panbooru.core.library.collectionSort
import org.panbooru.store.Database
import org.panbooru.store.exec
import org.panbooru.store.inChunks
import org.panbooru.store.query
import org.panbooru.store.transaction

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
}
