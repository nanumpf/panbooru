package org.panbooru.backend.library

import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.asSharedFlow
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

    /** Takes the favorite away. Task 4 turns this into the undoable removal. */
    suspend fun removeFavorite(itemId: String): LibraryResult<Unit> {
        val remoteId = db.write { c ->
            c.transaction {
                val remote = c.query(
                    "select saved_items.remote_id from favorites join saved_items on saved_items.id = favorites.item_id " +
                        "where favorites.item_id = ?",
                    itemId,
                ) { it.getText(0) }.firstOrNull()
                if (remote != null) c.exec("delete from favorites where item_id = ?", itemId)
                remote
            }
        } ?: return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Favorite was not found")
        emit(setOf(ChangeKind.Favorites, ChangeKind.Items), listOf(LibraryDelta.FavoriteRemoved(itemId, remoteId)))
        return LibraryResult.Ok(Unit)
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
}
