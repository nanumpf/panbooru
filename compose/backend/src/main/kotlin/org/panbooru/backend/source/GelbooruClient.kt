package org.panbooru.backend.source

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.SerializationException
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import org.panbooru.backend.SecretKeys
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.Secrets
import org.panbooru.backend.net.FetchKind
import org.panbooru.backend.net.FetchResult
import org.panbooru.backend.net.SafeClient
import org.panbooru.core.library.PostMetadata
import java.util.concurrent.ConcurrentHashMap

private const val API_BASE = "https://gelbooru.com/index.php"
private const val MAX_USER_ID = 64
private const val MAX_API_KEY = 256
/** Names per tag lookup request (sourceservice.cpp kTagChunk). */
private const val TAG_CHUNK = 100

private const val MSG_AUTH = "Gelbooru rejected the request"
private const val MSG_RATE_LIMITED = "Gelbooru is rate limiting requests. Try again shortly."
private const val MSG_UNAVAILABLE = "Gelbooru could not be reached"
private const val MSG_CREDENTIALS =
    "The saved Gelbooru credentials could not be read. Open Settings to allow keychain access or validate them again."
private const val MSG_INVALID = "Gelbooru returned an unreadable response"

private fun failure(reason: SourceResult.Reason) = SourceResult.Failure(
    reason,
    when (reason) {
        SourceResult.Reason.Auth -> MSG_AUTH
        SourceResult.Reason.RateLimited -> MSG_RATE_LIMITED
        SourceResult.Reason.Unavailable -> MSG_UNAVAILABLE
        SourceResult.Reason.Credentials -> MSG_CREDENTIALS
        SourceResult.Reason.Invalid -> MSG_INVALID
    },
)

/** Percent-encodes everything but RFC 3986 unreserved characters, like QUrl::toPercentEncoding. */
private fun encode(text: String): String {
    val out = StringBuilder()
    for (b in text.toByteArray(Charsets.UTF_8)) {
        val c = b.toInt() and 0xFF
        if (c in 'a'.code..'z'.code || c in 'A'.code..'Z'.code || c in '0'.code..'9'.code ||
            c == '-'.code || c == '.'.code || c == '_'.code || c == '~'.code
        ) out.append(c.toChar())
        else out.append('%').append("0123456789ABCDEF"[c shr 4]).append("0123456789ABCDEF"[c and 15])
    }
    return out.toString()
}

/**
 * The Gelbooru API (port of gelbooruclient.cpp and the search parts of sourceservice.cpp).
 * Upstream media URLs are kept in memory here and handed out only by [mediaUrl].
 * [apiBase] is for tests (a MockWebServer behind a test [SafeClient]).
 */
class GelbooruClient internal constructor(
    private val safe: SafeClient,
    private val secrets: Secrets,
    private val apiBase: String,
) : Source {
    constructor(safe: SafeClient, secrets: Secrets) : this(safe, secrets, API_BASE)

    private val mediaUrls = ConcurrentHashMap<String, PostUrls>()

    private sealed interface Upstream {
        data class Ok(val json: JsonElement) : Upstream
        data class Failed(val failure: SourceResult.Failure) : Upstream
    }

    private class Credentials(val userId: String, val apiKey: String)

    /**
     * Sends one API request. Without [override], the stored credentials are used: complete pairs
     * are appended, nothing stored means anonymous, and a partial or unreadable pair sends nothing.
     */
    private suspend fun request(params: List<Pair<String, String>>, override: Credentials? = null): Upstream {
        val credentials = override ?: run {
            val userId = secrets.get(SecretKeys.USER_ID)
            val apiKey = secrets.get(SecretKeys.API_KEY)
            if (userId == null || apiKey == null || userId.isEmpty() != apiKey.isEmpty())
                return Upstream.Failed(failure(SourceResult.Reason.Credentials))
            Credentials(userId, apiKey)
        }
        val all = buildList {
            add("page" to "dapi")
            add("json" to "1")
            addAll(params)
            if (credentials.userId.isNotEmpty() && credentials.apiKey.isNotEmpty()) {
                add("user_id" to credentials.userId)
                add("api_key" to credentials.apiKey)
            }
        }
        val url = apiBase + "?" + all.joinToString("&") { (k, v) -> encode(k) + "=" + encode(v) }
        return when (val r = safe.get(url, FetchKind.Api)) {
            is FetchResult.RateLimited -> Upstream.Failed(failure(SourceResult.Reason.RateLimited))
            is FetchResult.Http ->
                if (r.status == 401 || r.status == 403) Upstream.Failed(failure(SourceResult.Reason.Auth))
                else Upstream.Failed(failure(SourceResult.Reason.Invalid))
            is FetchResult.Rejected, is FetchResult.Network -> Upstream.Failed(failure(SourceResult.Reason.Unavailable))
            is FetchResult.Ok -> withContext(Dispatchers.Default) {
                val text = String(r.bytes, Charsets.UTF_8).trim()
                val json = if (text.startsWith("<")) null else try {
                    Json.parseToJsonElement(text)
                } catch (_: SerializationException) {
                    null
                }
                if (json == null) Upstream.Failed(failure(SourceResult.Reason.Invalid)) else Upstream.Ok(json)
            }
        }
    }

    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> {
        val r = request(listOf("s" to "post", "q" to "index", "tags" to tags, "limit" to "20", "pid" to page.coerceAtLeast(0).toString()))
        if (r is Upstream.Failed) return r.failure
        val json = (r as Upstream.Ok).json
        return withContext(Dispatchers.Default) {
            val normalized = normalizePosts(json)
            for (n in normalized)
                if (n.post.id.isNotEmpty() && n.urls.file.isNotEmpty()) mediaUrls[n.post.id] = n.urls
            SourceResult.Ok(SearchPage(normalized.map { it.post }, totalCount(json)))
        }
    }

    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> {
        val r = request(listOf("s" to "tag", "q" to "index", "name_pattern" to tagPrefix(prefix), "orderby" to "count", "limit" to "10"))
        if (r is Upstream.Failed) return r.failure
        return SourceResult.Ok(normalizeTags((r as Upstream.Ok).json))
    }

    /**
     * Port of the upstream half of SourceService::lookupTags: chunks of [TAG_CHUNK] names. Fails only
     * when a chunk failed and no tag came back at all.
     */
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> {
        val unique = names.filter { it.isNotEmpty() }.distinct()
        val fresh = LinkedHashMap<String, Tag>()
        var failure: SourceResult.Failure? = null
        for (chunk in unique.chunked(TAG_CHUNK)) {
            when (val r = request(listOf("s" to "tag", "q" to "index", "names" to chunk.joinToString(" ")))) {
                is Upstream.Ok -> for (t in normalizeTags(r.json)) if (t.name.isNotEmpty()) fresh[t.name] = t
                is Upstream.Failed -> if (failure == null) failure = r.failure
            }
        }
        failure?.let { if (fresh.isEmpty()) return it }
        return SourceResult.Ok(fresh.values.toList())
    }

    override fun hasCredentials(): Boolean =
        !secrets.get(SecretKeys.USER_ID).isNullOrEmpty() && !secrets.get(SecretKeys.API_KEY).isNullOrEmpty()

    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> {
        val probe = Credentials(userId.trim(), apiKey.trim())
        if (probe.userId.isEmpty() || probe.apiKey.isEmpty() || probe.userId.length > MAX_USER_ID || probe.apiKey.length > MAX_API_KEY)
            return SourceResult.Failure(SourceResult.Reason.Credentials, "Credentials are invalid")
        val r = request(listOf("s" to "post", "q" to "index", "limit" to "1"), probe)
        // A 200 with a JSON `success: false` body is how the API says "bad key".
        val rejected = when (r) {
            is Upstream.Ok -> ((r.json as? JsonObject)?.get("success") as? JsonPrimitive)?.booleanOrNull == false
            is Upstream.Failed -> r.failure.reason == SourceResult.Reason.Auth || r.failure.reason == SourceResult.Reason.Invalid
        }
        if (rejected) return SourceResult.Failure(SourceResult.Reason.Auth, "Gelbooru rejected the credentials")
        if (r is Upstream.Failed) return r.failure
        if (!replaceCredentials(probe))
            return SourceResult.Failure(SourceResult.Reason.Credentials, "Credentials could not be stored. The saved ones are still in use")
        secrets.set(SecretKeys.VALIDATED, "1")
        return SourceResult.Ok(Unit)
    }

    /** Writes both values or neither (a failed second write restores the first). */
    private fun replaceCredentials(next: Credentials): Boolean {
        val previousUserId = secrets.get(SecretKeys.USER_ID).orEmpty()
        if (!secrets.set(SecretKeys.USER_ID, next.userId)) return false
        if (secrets.set(SecretKeys.API_KEY, next.apiKey)) return true
        if (previousUserId.isEmpty()) secrets.remove(SecretKeys.USER_ID)
        else secrets.set(SecretKeys.USER_ID, previousUserId)
        return false
    }

    override fun saveSourceFor(post: Post): SaveSource? = metadataFor(post)?.let { SaveSource.Remote(it) }

    /**
     * What a save needs of [post]: the post as the source handed it out, with the file and preview
     * URLs this client remembers for it. Null when the URLs are unknown. The file size is not part
     * of the normalized post, so it stays unset.
     */
    internal fun metadataFor(post: Post): PostMetadata? {
        val urls = mediaUrls[post.id] ?: return null
        return PostMetadata(
            remoteId = post.id,
            tags = post.tags,
            width = post.width.toDouble(),
            height = post.height.toDouble(),
            fileUrl = urls.file,
            previewUrl = urls.preview,
            rating = post.rating.trim(),
            score = post.score?.toDouble(),
            postedAt = post.postedAtMs?.toDouble(),
        )
    }

    /** The upstream URL for [key], from the posts this client has returned; a missing sample is the file. */
    fun mediaUrl(key: MediaKey): String? {
        val urls = mediaUrls[key.postId] ?: return null
        return when (key.variant) {
            MediaKey.Variant.Preview -> urls.preview
            MediaKey.Variant.Sample -> urls.sample ?: urls.file
            MediaKey.Variant.File -> urls.file
        }
    }
}
