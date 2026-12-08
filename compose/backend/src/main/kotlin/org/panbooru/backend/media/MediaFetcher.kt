package org.panbooru.backend.media

import coil3.ComponentRegistry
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
import okio.FileSystem
import okio.Path.Companion.toOkioPath
import org.panbooru.backend.net.FetchKind
import org.panbooru.backend.net.SafeClient
import org.panbooru.backend.source.GelbooruClient
import org.panbooru.backend.source.MediaKey
import java.io.IOException
import org.panbooru.backend.net.FetchResult as NetResult

/** Which recipe a variant loads: Preview is the gallery thumb, Sample the viewer image, File the original. */
fun recipeFor(variant: MediaKey.Variant): Recipe? = when (variant) {
    MediaKey.Variant.Preview -> Recipe.Thumb
    MediaKey.Variant.Sample -> Recipe.Display
    MediaKey.Variant.File -> null
}

private val EXTENSION = Regex("""\.([A-Za-z0-9]{1,5})$""")

/**
 * Media files on disk for a [MediaKey]: from the derivative cache, else fetched through
 * [SafeClient] and rendered with the variant's recipe (File variants are stored as is).
 * Upstream URLs never leave this class; errors never contain them.
 */
class MediaFiles(
    private val client: GelbooruClient,
    private val safe: SafeClient,
    private val cache: DerivativeCache,
    private val io: CoroutineDispatcher = Dispatchers.IO,
) {
    /** The cached file for [key], or null when it has not been fetched yet. */
    suspend fun cached(key: MediaKey): java.io.File? = withContext(io) { cachedNow(key) }

    private fun cachedNow(key: MediaKey) = cache.get(dirFor(key.variant), key.postId)

    /**
     * Throws [IOException] when the post is unknown, the fetch fails or the image cannot be rendered.
     * Originals stream to disk; derivatives are read into memory (capped by [SafeClient.get]) to render.
     */
    suspend fun get(key: MediaKey): java.io.File = withContext(io) {
        cachedNow(key)?.let { return@withContext it }
        val url = client.mediaUrl(key) ?: throw IOException("unknown media")
        fetch(url, key.variant, key.postId)
    }

    /** The cached file of [variant] stored under [id], or null. */
    internal suspend fun cachedAs(variant: MediaKey.Variant, id: String): java.io.File? =
        withContext(io) { cache.get(dirFor(variant), id) }

    /**
     * Fetches [url] through [SafeClient] (the media request: headers and destination policy) and
     * stores it under [id]: as is for File, rendered with the variant's recipe otherwise.
     */
    internal suspend fun fetch(url: String, variant: MediaKey.Variant, id: String): java.io.File = withContext(io) {
        val recipe = recipeFor(variant)
        val dirName = dirFor(variant)
        if (recipe == null) {
            val ext = EXTENSION.find(url.substringBefore('?'))?.groupValues?.get(1)?.lowercase() ?: "bin"
            val staged = cache.staging() ?: throw IOException("media could not be cached")
            check(safe.download(url, FetchKind.Media, staged))
            return@withContext cache.adopt(dirName, id, ext, staged) ?: throw IOException("media could not be cached")
        }
        val bytes = (check(safe.get(url, FetchKind.Media)) as NetResult.Ok).bytes
        store(bytes, recipe, id)
    }

    /** Renders a local [source] file with the recipe of [variant] (not File) and stores it under [id]. */
    internal suspend fun renderLocal(source: java.io.File, variant: MediaKey.Variant, id: String): java.io.File = withContext(io) {
        val recipe = recipeFor(variant) ?: throw IOException("media could not be rendered")
        if (source.length() > MAX_SOURCE_BYTES) throw IOException("media could not be rendered")
        store(source.readBytes(), recipe, id)
    }

    private suspend fun store(bytes: ByteArray, recipe: Recipe, id: String): java.io.File {
        val rendered = withContext(Dispatchers.Default) { render(bytes, recipe) }
            ?: throw IOException("media could not be rendered")
        return cache.put(recipe.dirName, id, rendered.extension, rendered.bytes) ?: throw IOException("media could not be cached")
    }

    private fun dirFor(variant: MediaKey.Variant) = recipeFor(variant)?.dirName ?: "original"

    private fun check(r: NetResult): NetResult = when (r) {
        is NetResult.Ok -> r
        is NetResult.Http -> throw IOException("media request failed: HTTP ${r.status}")
        is NetResult.Rejected -> throw IOException("media request refused: ${r.reason}")
        is NetResult.RateLimited -> throw IOException("media request rate limited")
        is NetResult.Network -> throw IOException("media request failed: ${r.message}")
    }
}

/** Loads a [MediaKey] for Coil through [MediaFiles]. */
internal class MediaFetcher(private val key: MediaKey, private val files: MediaFiles) : Fetcher {
    override suspend fun fetch(): FetchResult {
        val cached = files.cached(key)
        val file = cached ?: files.get(key)
        return SourceFetchResult(
            ImageSource(file.toOkioPath(), FileSystem.SYSTEM),
            mimeType = null,
            dataSource = if (cached != null) DataSource.DISK else DataSource.NETWORK,
        )
    }

    class Factory(private val files: MediaFiles) : Fetcher.Factory<MediaKey> {
        override fun create(data: MediaKey, options: Options, imageLoader: ImageLoader): Fetcher = MediaFetcher(data, files)
    }
}

internal class MediaKeyer : Keyer<MediaKey> {
    override fun key(data: MediaKey, options: Options) = "panbooru:${data.variant}:${data.postId}"
}

/**
 * Adds the [MediaKey] fetcher and keyer to a component registry, and with [items] those of
 * [ItemMediaKey] and [CoverPreviewKey].
 */
fun ComponentRegistry.Builder.addPanbooruMedia(files: MediaFiles, items: ItemMedia? = null): ComponentRegistry.Builder = apply {
    add(MediaFetcher.Factory(files))
    add(MediaKeyer())
    if (items != null) addItemMedia(items)
}

/**
 * Registers the [MediaKey] fetcher and keyer. Coil's `components { }` replaces the whole registry,
 * so a loader that needs more components uses [addPanbooruMedia] inside its one `components` block.
 */
fun ImageLoader.Builder.panbooruMedia(files: MediaFiles, items: ItemMedia? = null): ImageLoader.Builder =
    components { addPanbooruMedia(files, items) }

fun ImageLoader.Builder.panbooruMedia(client: GelbooruClient, safe: SafeClient, cache: DerivativeCache): ImageLoader.Builder =
    panbooruMedia(MediaFiles(client, safe, cache))
