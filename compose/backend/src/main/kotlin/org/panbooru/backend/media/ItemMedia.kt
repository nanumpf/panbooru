package org.panbooru.backend.media

import coil3.ImageLoader
import coil3.decode.DataSource
import coil3.decode.ImageSource
import coil3.fetch.FetchResult
import coil3.fetch.Fetcher
import coil3.fetch.SourceFetchResult
import coil3.key.Keyer
import coil3.request.Options
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.JsonPrimitive
import okio.FileSystem
import okio.Path.Companion.toOkioPath
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryPaths
import org.panbooru.backend.library.isSqliteError
import org.panbooru.backend.library.parseSnapshot
import org.panbooru.backend.source.MediaKey
import org.panbooru.store.Database
import org.panbooru.store.query
import java.io.File
import java.io.IOException

/** One media file of a library item, addressed by its item id (no URL). */
data class ItemMediaKey(val itemId: String, val variant: MediaKey.Variant)

/** The stored cover preview `cover-previews/<itemId>.webp`. */
data class CoverPreviewKey(val itemId: String)

private val ID_WORD = Regex("[A-Za-z0-9_-]+")

/** What the database says about an item's media: the snapshot URLs and a ready original's path. */
private class ItemSource(val fileUrl: String, val previewUrl: String, val originalPath: String?)

/**
 * Media of library items (port of how `itemImagePath` and the item media refs resolve in Qt). It
 * resolves from the database, never from the source's in-memory URLs, so it works after a restart:
 * a ready original under `originals/` first, rendered through the M1 recipes; otherwise the
 * snapshot's `previewUrl` (Preview) or `fileUrl` (Sample and File), fetched through [MediaFiles]
 * (and so [org.panbooru.backend.net.SafeClient]). Derivatives are cached as `item-<itemId>`.
 * Upstream URLs never leave this class; errors never contain them.
 */
class ItemMedia(
    private val db: Database,
    private val paths: LibraryPaths,
    private val files: MediaFiles,
    private val io: CoroutineDispatcher = Dispatchers.IO,
) {
    constructor(library: Library, files: MediaFiles) : this(library.db, library.paths, files)

    private fun cacheId(itemId: String) = "item-$itemId"

    /** The cached derivative (or downloaded file) for [key], or null. A ready original is not looked up here. */
    suspend fun cached(key: ItemMediaKey): File? =
        if (ID_WORD.matches(key.itemId)) files.cachedAs(key.variant, cacheId(key.itemId)) else null

    /** Throws [IOException] when the item is unknown, the fetch fails or the image cannot be rendered. */
    suspend fun get(key: ItemMediaKey): File {
        if (!ID_WORD.matches(key.itemId)) throw IOException("unknown media")
        val source = try {
            db.read { c -> c.itemSource(key.itemId) }
        } catch (e: Exception) {
            // A database error is a missing file to the viewer and Coil, which expect IOException.
            if (!isSqliteError(e)) throw e
            throw IOException("library unavailable")
        } ?: throw IOException("unknown media")
        val original = source.originalPath?.let { withContext(io) { resolveStored(it) } }
        if (original != null && key.variant == MediaKey.Variant.File) return original
        files.cachedAs(key.variant, cacheId(key.itemId))?.let { return it }
        if (original != null) return files.renderLocal(original, key.variant, cacheId(key.itemId))
        val url = when (key.variant) {
            MediaKey.Variant.Preview -> source.previewUrl.ifEmpty { source.fileUrl }
            MediaKey.Variant.Sample, MediaKey.Variant.File -> source.fileUrl
        }
        if (url.isEmpty()) throw IOException("unknown media")
        return files.fetch(url, key.variant, cacheId(key.itemId))
    }

    /** The preview file of [key]; throws [IOException] when there is none. */
    suspend fun coverPreview(key: CoverPreviewKey): File = withContext(io) {
        if (!ID_WORD.matches(key.itemId)) throw IOException("unknown cover preview")
        File(paths.coverPreviews, "${key.itemId}.webp").takeIf { it.isFile } ?: throw IOException("unknown cover preview")
    }

    /** Port of resolveStored (albumdeps.cpp): relative to the data root, then to `originals/`. */
    private fun resolveStored(relativePath: String): File? {
        if (relativePath.isEmpty() || relativePath.startsWith("/") || relativePath.contains("..")) return null
        return listOf(paths.root, paths.originals).map { File(it, relativePath) }.firstOrNull { it.isFile }
    }
}

private fun androidx.sqlite.SQLiteConnection.itemSource(itemId: String): ItemSource? = query(
    "select post_snapshots.snapshot, media_objects.relative_path, media_objects.state from saved_items " +
        "join post_snapshots on post_snapshots.id = saved_items.snapshot_id " +
        "left join media_objects on media_objects.id = saved_items.media_id where saved_items.id = ?",
    itemId,
) { st ->
    val snapshot = parseSnapshot(st.getText(0))
    fun url(name: String) = (snapshot[name] as? JsonPrimitive)?.takeIf { it.isString }?.content?.trim().orEmpty()
    val ready = !st.isNull(1) && !st.isNull(2) && st.getText(2) == "ready"
    ItemSource(url("fileUrl"), url("previewUrl"), if (ready) st.getText(1) else null)
}.firstOrNull()

internal class ItemMediaFetcher(private val key: ItemMediaKey, private val provider: suspend () -> ItemMedia) : Fetcher {
    override suspend fun fetch(): FetchResult {
        val items = provider()
        val cached = items.cached(key)
        val file = cached ?: items.get(key)
        return SourceFetchResult(
            ImageSource(file.toOkioPath(), FileSystem.SYSTEM),
            mimeType = null,
            dataSource = if (cached != null) DataSource.DISK else DataSource.NETWORK,
        )
    }

    class Factory(private val items: suspend () -> ItemMedia) : Fetcher.Factory<ItemMediaKey> {
        override fun create(data: ItemMediaKey, options: Options, imageLoader: ImageLoader): Fetcher = ItemMediaFetcher(data, items)
    }
}

internal class ItemMediaKeyer : Keyer<ItemMediaKey> {
    override fun key(data: ItemMediaKey, options: Options) = "panbooru:item:${data.variant}:${data.itemId}"
}

internal class CoverPreviewFetcher(private val key: CoverPreviewKey, private val items: suspend () -> ItemMedia) : Fetcher {
    override suspend fun fetch(): FetchResult = SourceFetchResult(
        ImageSource(items().coverPreview(key).toOkioPath(), FileSystem.SYSTEM),
        mimeType = "image/webp",
        dataSource = DataSource.DISK,
    )

    class Factory(private val items: suspend () -> ItemMedia) : Fetcher.Factory<CoverPreviewKey> {
        override fun create(data: CoverPreviewKey, options: Options, imageLoader: ImageLoader): Fetcher = CoverPreviewFetcher(data, items)
    }
}

internal class CoverPreviewKeyer : Keyer<CoverPreviewKey> {
    override fun key(data: CoverPreviewKey, options: Options) = "panbooru:cover-preview:${data.itemId}"
}

internal fun coil3.ComponentRegistry.Builder.addItemMedia(items: ItemMedia) = addItemMedia { items }

/**
 * Registers the [ItemMediaKey] and [CoverPreviewKey] fetchers and keyers for an [ItemMedia] that
 * becomes available later (the library opens off the main thread): a fetch suspends in [items]
 * until it is, and fails with the [IOException] [items] throws when it never will be.
 */
fun coil3.ComponentRegistry.Builder.addItemMedia(items: suspend () -> ItemMedia): coil3.ComponentRegistry.Builder = apply {
    add(ItemMediaFetcher.Factory(items))
    add(ItemMediaKeyer())
    add(CoverPreviewFetcher.Factory(items))
    add(CoverPreviewKeyer())
}
