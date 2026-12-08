package org.panbooru.backend.source

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.OffsetDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeParseException

// Port of src/backend/source/gelboorunormalize.cpp.

data class Post(
    val id: String,
    val tags: List<String>,
    val width: Int,
    val height: Int,
    val rating: String,
    val score: Int?,
    val postedAtMs: Long?,
    val mediaType: MediaType,
)

enum class MediaType { Image, Animated, Video }

data class Tag(val name: String, val category: String, val count: Long)

/** Upstream URLs of one post. They stay inside the backend (see [GelbooruClient.mediaUrl]). */
internal data class PostUrls(val file: String, val preview: String, val sample: String?)

internal data class NormalizedPost(val post: Post, val urls: PostUrls)

private fun str(v: JsonElement?): String {
    if (v !is JsonPrimitive) return ""
    if (v.isString) return v.content
    val d = v.content.toDoubleOrNull() ?: return ""
    return if (d == d.toLong().toDouble()) d.toLong().toString() else v.content
}

private fun num(v: JsonElement?): Double? {
    if (v !is JsonPrimitive) return null
    val text = if (v.isString) v.content.trim() else v.content
    return text.toDoubleOrNull()?.takeIf { it.isFinite() }
}

private fun records(v: JsonElement?): List<JsonObject> = when (v) {
    is JsonArray -> v.filterIsInstance<JsonObject>()
    is JsonObject -> listOf(v)
    else -> emptyList()
}

private val MONTHS = listOf("Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec")
private val GELBOORU_DATE =
    Regex("""^\s*(?:\w{3},?\s+)?(\w{3})\s+(\d{1,2})\s+(\d{1,2}):(\d{2}):(\d{2})\s+([+-]\d{4})\s+(\d{4})\s*$""")

/** Gelbooru's `created_at` ("Sat Nov 28 04:01:06 -0600 2026") or an ISO date, in ms since the epoch. */
fun postedAtMs(value: String): Long? {
    if (value.isEmpty()) return null
    GELBOORU_DATE.matchEntire(value)?.let { m ->
        val g = m.groupValues
        val month = MONTHS.indexOf(g[1].take(1).uppercase() + g[1].drop(1).lowercase()) + 1
        if (month > 0) {
            try {
                val local = LocalDateTime.of(g[7].toInt(), month, g[2].toInt(), g[3].toInt(), g[4].toInt(), g[5].toInt())
                val off = g[6]
                val sign = if (off.startsWith("-")) -1 else 1
                val offset = (off.substring(1, 3).toInt() * 3600 + off.substring(3, 5).toInt() * 60) * sign
                return local.toInstant(ZoneOffset.UTC).toEpochMilli() - offset * 1000L
            } catch (_: java.time.DateTimeException) {
                // invalid date or time: fall through to ISO
            }
        }
    }
    return try {
        OffsetDateTime.parse(value).toInstant().toEpochMilli()
    } catch (_: DateTimeParseException) {
        try {
            LocalDateTime.parse(value).toInstant(ZoneOffset.UTC).toEpochMilli()
        } catch (_: DateTimeParseException) {
            try {
                LocalDate.parse(value).atStartOfDay().toInstant(ZoneOffset.UTC).toEpochMilli()
            } catch (_: DateTimeParseException) {
                null
            }
        }
    }
}

/** `@attributes.count` when it is a positive integer. */
fun totalCount(json: JsonElement): Long? {
    val attrs = (json as? JsonObject)?.get("@attributes") as? JsonObject ?: return null
    val n = num(attrs["count"]) ?: return null
    return if (n == n.toLong().toDouble() && n > 0) n.toLong() else null
}

fun tagCategory(type: String): String = when (type) {
    "0" -> "general"
    "1" -> "artist"
    "3" -> "copyright"
    "4" -> "character"
    "5" -> "metadata"
    else -> "unknown"
}

private fun urlPath(url: String): String {
    val rest = url.substringAfter("://", url)
    val start = rest.indexOf('/')
    if (start < 0) return ""
    return rest.substring(start).substringBefore('?').substringBefore('#')
}

private val VIDEO_PATH = Regex("""\.(mp4|webm|mkv|mov|m4v|ogv)$""", RegexOption.IGNORE_CASE)
private val ANIMATED_PATH = Regex("""\.(gif|apng)$""", RegexOption.IGNORE_CASE)

fun isVideoUrl(url: String): Boolean = VIDEO_PATH.containsMatchIn(urlPath(url))

private val ENTITY = Regex("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|amp|quot|apos|lt|gt);")

/** Decodes the HTML entities Gelbooru leaves in tag names; invalid code points stay as written. */
fun decodeEntities(text: String): String {
    if ('&' !in text) return text
    return ENTITY.replace(text) { m ->
        val e = m.groupValues[1]
        val code = when {
            e == "amp" -> '&'.code
            e == "quot" -> '"'.code
            e == "apos" -> '\''.code
            e == "lt" -> '<'.code
            e == "gt" -> '>'.code
            e.startsWith("#x") || e.startsWith("#X") -> e.substring(2).toInt(16)
            else -> e.substring(1).toInt()
        }
        if (code == 0 || code > 0x10FFFF || code in 0xD800..0xDFFF) m.value
        else String(Character.toChars(code))
    }
}

private val WHITESPACE = Regex("\\s+")

internal fun normalizePosts(json: JsonElement): List<NormalizedPost> {
    val root = json as? JsonObject ?: return emptyList()
    return records(root["post"]).map { p ->
        val file = str(p["file_url"])
        val preview = str(p["preview_url"]).ifEmpty { file }
        val sample = str(p["sample_url"]).takeIf { it.isNotEmpty() && it != file }
        val mediaType = when {
            isVideoUrl(file) -> MediaType.Video
            ANIMATED_PATH.containsMatchIn(urlPath(file)) -> MediaType.Animated
            else -> MediaType.Image
        }
        val post = Post(
            id = str(p["id"]),
            tags = str(p["tags"]).split(WHITESPACE).filter { it.isNotEmpty() }.map(::decodeEntities),
            width = num(p["width"])?.toInt() ?: 0,
            height = num(p["height"])?.toInt() ?: 0,
            rating = str(p["rating"]),
            score = num(p["score"])?.toInt(),
            postedAtMs = postedAtMs(str(p["created_at"])),
            mediaType = mediaType,
        )
        NormalizedPost(post, PostUrls(file, preview, sample))
    }
}

fun normalizeTags(json: JsonElement): List<Tag> {
    val root = json as? JsonObject ?: return emptyList()
    return records(root["tag"]).map { t ->
        Tag(decodeEntities(str(t["name"])), tagCategory(str(t["type"])), num(t["count"])?.toLong() ?: 0)
    }
}

private val RATING_ORDER = listOf("general", "sensitive", "questionable", "explicit")

fun compileRatingTags(selected: List<String>): String {
    val chosen = RATING_ORDER.filter { it in selected }
    if (chosen.isEmpty() || chosen.size == RATING_ORDER.size) return ""
    if (chosen.size == 1) return "rating:" + chosen.first()
    return RATING_ORDER.reversed().filter { it !in chosen }.joinToString(" ") { "-rating:$it" }
}

/** A `name_pattern` that matches tags starting with [pattern] (SQL LIKE escaping). */
fun tagPrefix(pattern: String): String {
    if (pattern.isEmpty()) return pattern
    val out = StringBuilder()
    for (c in pattern) {
        if (c == '\\' || c == '%' || c == '_') out.append('\\')
        out.append(c)
    }
    return out.append('%').toString()
}
