package org.panbooru.backend.media

import coil3.ImageLoader
import coil3.decode.DataSource
import coil3.decode.ImageSource
import coil3.fetch.FetchResult
import coil3.fetch.Fetcher
import coil3.fetch.SourceFetchResult
import coil3.key.Keyer
import coil3.request.Options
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
 * Loads a [MediaKey] for Coil: from the derivative cache, else fetched through [SafeClient] and
 * rendered with the variant's recipe. Upstream URLs never leave this class.
 */
internal class MediaFetcher(
    private val key: MediaKey,
    private val client: GelbooruClient,
    private val safe: SafeClient,
    private val cache: DerivativeCache,
) : Fetcher {
    override suspend fun fetch(): FetchResult {
        val recipe = recipeFor(key.variant)
        val dirName = recipe?.dirName ?: "original"
        cache.get(dirName, key.postId)?.let { return result(it, DataSource.DISK) }
        val url = client.mediaUrl(key) ?: throw IOException("unknown media")
        val bytes = when (val r = safe.get(url, FetchKind.Media)) {
            is NetResult.Ok -> r.bytes
            is NetResult.Http -> throw IOException("media request failed: HTTP ${r.status}")
            is NetResult.Rejected -> throw IOException("media request refused: ${r.reason}")
            is NetResult.RateLimited -> throw IOException("media request rate limited")
            is NetResult.Network -> throw IOException("media request failed: ${r.message}")
        }
        val file = if (recipe == null) {
            val ext = EXTENSION.find(url.substringBefore('?'))?.groupValues?.get(1)?.lowercase() ?: "bin"
            cache.put(dirName, key.postId, ext, bytes)
        } else {
            val rendered = withContext(Dispatchers.Default) { render(bytes, recipe) }
                ?: throw IOException("media could not be rendered")
            cache.put(dirName, key.postId, rendered.extension, rendered.bytes)
        } ?: throw IOException("media could not be cached")
        return result(file, DataSource.NETWORK)
    }

    private fun result(file: java.io.File, source: DataSource) =
        SourceFetchResult(ImageSource(file.toOkioPath(), FileSystem.SYSTEM), mimeType = null, dataSource = source)

    class Factory(
        private val client: GelbooruClient,
        private val safe: SafeClient,
        private val cache: DerivativeCache,
    ) : Fetcher.Factory<MediaKey> {
        override fun create(data: MediaKey, options: Options, imageLoader: ImageLoader): Fetcher =
            MediaFetcher(data, client, safe, cache)
    }
}

internal class MediaKeyer : Keyer<MediaKey> {
    override fun key(data: MediaKey, options: Options) = "panbooru:${data.variant}:${data.postId}"
}

/** Registers the [MediaKey] fetcher and keyer. */
fun ImageLoader.Builder.panbooruMedia(client: GelbooruClient, safe: SafeClient, cache: DerivativeCache): ImageLoader.Builder =
    components {
        add(MediaFetcher.Factory(client, safe, cache))
        add(MediaKeyer())
    }
