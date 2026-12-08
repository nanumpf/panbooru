package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.panbooru.backend.Log
import org.panbooru.backend.media.ItemMedia
import org.panbooru.backend.media.ItemMediaKey
import org.panbooru.backend.media.MediaFiles
import org.panbooru.backend.source.MediaKey
import org.panbooru.store.exec
import org.panbooru.store.query
import java.io.File
import java.io.IOException

/** Image files for cover work; null when an image cannot be had. */
interface CoverImages {
    /** A library item's image (its thumb), or its stored cover preview. */
    suspend fun item(itemId: String): File?

    /** A source post's image. */
    suspend fun remote(key: MediaKey): File?
}

/** [CoverImages] over the media pipeline: item thumbs through [ItemMedia], posts through [MediaFiles]. */
class MediaCoverImages(private val items: ItemMedia, private val files: MediaFiles, private val paths: LibraryPaths) : CoverImages {
    override suspend fun item(itemId: String): File? = try {
        items.get(ItemMediaKey(itemId, MediaKey.Variant.Preview))
    } catch (_: IOException) {
        withContext(Dispatchers.IO) { coverPreviewFile(paths, itemId) }
    }

    override suspend fun remote(key: MediaKey): File? = try {
        files.get(key)
    } catch (_: IOException) {
        null
    }
}

/** A saved search result offered for its cover: [id] is the post id, [key] its image. */
data class CoverCandidate(val id: String, val key: MediaKey)

private val ID_WORD = Regex("[A-Za-z0-9_-]+")

private fun SQLiteConnection.coverColumns(table: CoverTable, id: String): CoverColumns? = query(
    "select cover_saved, cover_auto_stopped, cover_primary, cover_support_1, cover_support_2, cover_support_3 " +
        "from ${table.table} where id = ?",
    id,
) { st -> CoverColumns(st.getLong(0) == 1L, st.getLong(1) == 1L, (2..5).map { if (st.isNull(it)) null else st.getText(it) }) }
    .firstOrNull()

/**
 * Automatic and manual cover work that touches image files (port of coverworker.cpp). Database
 * steps run on the store's threads, image work on [scope]; work for one album or saved search runs
 * in order, different ones side by side. Constructing it hooks it into [library]: a new album
 * membership refreshes that album's cover, a manual cover gets its preview files.
 */
class CoverWorker(
    private val library: Library,
    private val images: CoverImages,
    private val scope: CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.Default),
) {
    private val paths = library.paths
    private val lock = Any()
    /** Queued jobs per key; a key is present while its chain runs. */
    private val chains = HashMap<String, ArrayDeque<suspend () -> Unit>>()
    private var pending = 0
    private val idleFlow = MutableStateFlow(true)

    /** True when no cover work is queued or running. */
    val idle: StateFlow<Boolean> = idleFlow.asStateFlow()

    init {
        library.onAlbumItemAdded = ::refreshAlbum
        library.onManualCover = ::persistManualPreviews
    }

    private fun enqueue(key: String, job: suspend () -> Unit) {
        synchronized(lock) {
            pending++
            idleFlow.value = false
            val queue = chains[key]
            if (queue != null) {
                queue.addLast(job)
                return
            }
            chains[key] = ArrayDeque()
        }
        scope.launch { runChain(key, job) }
    }

    private suspend fun runChain(key: String, first: suspend () -> Unit) {
        var job: (suspend () -> Unit)? = first
        try {
            while (job != null) {
                try {
                    job()
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    Log.redacted("panbooru", "Cover update failed: ${e.javaClass.simpleName}")
                }
                job = synchronized(lock) {
                    pending--
                    val queue = chains.getValue(key)
                    if (queue.isEmpty()) {
                        chains.remove(key)
                        if (pending == 0) idleFlow.value = true
                        null
                    } else {
                        queue.removeFirst()
                    }
                }
            }
        } finally {
            if (job != null) {
                // Cancelled: the running job and everything still queued for the key are dropped.
                synchronized(lock) {
                    pending -= 1 + (chains.remove(key)?.size ?: 0)
                    if (pending == 0) idleFlow.value = true
                }
            }
        }
    }

    /** Run after a post is added to an album. Manual covers and stopped automatic covers stay put. */
    fun refreshAlbum(albumId: String) = enqueue("album:$albumId") {
        val plan = library.db.read { c ->
            val row = c.coverColumns(CoverTable.Albums, albumId) ?: return@read null
            if (row.saved || row.autoStopped) return@read null
            row to c.albumMemberIds(albumId)
        } ?: return@enqueue
        val (row, ids) = plan
        val primaryId = row.slotIds[0] ?: ids.firstOrNull() ?: return@enqueue
        val primary = images.item(primaryId)?.let { CoverFile(primaryId, it) } ?: return@enqueue
        val seen = hashSetOf(primaryId)
        val others = ArrayList<CoverFile>()
        for (id in ids) {
            if (id in seen) continue
            val file = images.item(id) ?: continue
            seen.add(id)
            others.add(CoverFile(id, file))
        }
        if (others.size + 1 >= 4) commit(CoverTable.Albums, albumId, row, primary, others)
    }

    /**
     * Saved-search covers recalculate when an open has fetched results. The primary is the first
     * usable result and is never replaced; supports change only while the cover is automatic and not
     * stopped, and only when at least four distinct images can be sampled.
     */
    fun refreshSavedSearch(id: String, results: List<CoverCandidate>) {
        if (results.isEmpty()) return
        enqueue("saved:$id") {
            val row = library.db.read { c -> c.coverColumns(CoverTable.SavedSearches, id) } ?: return@enqueue
            if (row.saved || row.autoStopped) return@enqueue
            // Failures are remembered too, so a duplicate id is not fetched again.
            val files = HashMap<String, File?>()
            suspend fun usable(c: CoverCandidate): File? {
                if (!ID_WORD.matches(c.id)) return null
                if (c.id in files) return files[c.id]
                return images.remote(c.key).also { files[c.id] = it }
            }
            if (row.slotIds[0] == null) {
                val first = results.firstOrNull { it.id.isNotEmpty() } ?: return@enqueue
                if (usable(first) == null) return@enqueue
            }
            val ordered = ArrayList<CoverFile>()
            val seen = HashSet<String>()
            for (c in results) {
                if (c.id in seen) continue
                val file = usable(c) ?: continue
                seen.add(c.id)
                ordered.add(CoverFile(c.id, file))
            }
            val primaryId = row.slotIds[0] ?: ordered.firstOrNull()?.id ?: return@enqueue
            val primary = ordered.firstOrNull { it.id == primaryId }
                ?: images.item(primaryId)?.let { CoverFile(primaryId, it) }
                ?: return@enqueue
            val others = ordered.filter { it.id != primaryId }
            if (others.size + 1 >= 4) commit(CoverTable.SavedSearches, id, row, primary, others)
        }
    }

    /**
     * Makes sure every slot of a manual cover has a preview file (for items that later leave the
     * library), then releases previews nothing references. The cover row is already stored.
     */
    internal fun persistManualPreviews(table: CoverTable, id: String, slots: List<String?>) =
        enqueue("manual:${table.table}:$id") {
            for (itemId in slots) {
                if (itemId == null || withContext(Dispatchers.IO) { coverPreviewFile(paths, itemId) } != null) continue
                val file = images.item(itemId) ?: continue
                withContext(Dispatchers.IO) { writeCoverPreview(paths, itemId, file) }
            }
            library.db.write { c -> c.releaseUnreferencedCoverPreviews(paths) }
        }

    /**
     * Samples colours and chooses supports, writes the previews of the chosen faces, then stores the
     * choice unless the cover was locked meanwhile. Preview files are written (and held from the
     * sweep) before the row that references them commits.
     */
    private suspend fun commit(table: CoverTable, id: String, row: CoverColumns, primary: CoverFile, others: List<CoverFile>) {
        val match = withContext(Dispatchers.Default) { matchCoverColors(primary, others) } ?: return
        val supports = List(3) { match.supports.getOrNull(it)?.id }
        val changed = row.slotIds != listOf(primary.id) + supports || row.autoStopped != match.stopped
        val faces = listOf(primary) + match.supports.mapNotNull { s -> others.firstOrNull { it.id == s.id } }
        val held = faces.map { it.id }
        paths.holdPreviews(held)
        try {
            withContext(Dispatchers.IO) { for (face in faces) writeCoverPreview(paths, face.id, face.file) }
            if (changed) {
                val stored = library.db.write { c ->
                    c.exec(
                        "update ${table.table} set cover_primary = ?, cover_support_1 = ?, cover_support_2 = ?, " +
                            "cover_support_3 = ?, cover_auto_stopped = ? where id = ? and cover_saved = 0 and cover_auto_stopped = 0",
                        primary.id, supports[0], supports[1], supports[2], if (match.stopped) 1 else 0, id,
                    )
                    c.query("select changes()") { it.getLong(0) }.first() > 0
                }
                if (stored) library.emit(setOf(if (table == CoverTable.Albums) ChangeKind.Albums else ChangeKind.Saved))
            }
        } finally {
            paths.releasePreviews(held)
        }
        library.db.write { c -> c.releaseUnreferencedCoverPreviews(paths) }
    }
}
