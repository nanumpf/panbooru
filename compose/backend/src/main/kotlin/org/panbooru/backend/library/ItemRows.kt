package org.panbooru.backend.library

import androidx.sqlite.SQLiteStatement
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive

// Port of itemjson.cpp: a saved_items row joined with its snapshot, and the post it becomes.

/** A row of [savedItemSelect]; [addedAt] is -1 when the query had no added-at column. */
internal class SavedRow(
    val id: String,
    val source: String,
    val remoteId: String,
    val snapshot: JsonObject,
    val addedAt: Long,
    val mediaState: String,
    val jobState: String,
    val jobError: String,
)

/** The column list [savedRowFromQuery] reads. [addedAtColumn] is an SQL expression, or empty for none. */
internal fun savedItemSelect(addedAtColumn: String = ""): String =
    "saved_items.id, saved_items.source, saved_items.remote_id, post_snapshots.snapshot, " +
        "${addedAtColumn.ifEmpty { "null" }}, media_objects.state, jobs.state, jobs.error"

internal const val SAVED_ITEM_JOINS =
    "left join media_objects on media_objects.id = saved_items.media_id " +
        "left join jobs on jobs.item_id = saved_items.id and jobs.kind = 'original'"

internal fun parseSnapshot(text: String): JsonObject =
    runCatching { Json.parseToJsonElement(text) as? JsonObject }.getOrNull() ?: JsonObject(emptyMap())

private fun SQLiteStatement.textOrEmpty(i: Int) = if (isNull(i)) "" else getText(i)

internal fun savedRowFromQuery(st: SQLiteStatement) = SavedRow(
    id = st.getText(0),
    source = st.getText(1),
    remoteId = st.getText(2),
    snapshot = parseSnapshot(st.getText(3)),
    addedAt = if (st.isNull(4)) -1 else st.getLong(4),
    mediaState = st.textOrEmpty(5),
    jobState = st.textOrEmpty(6),
    jobError = st.textOrEmpty(7),
)

private fun JsonObject.text(key: String): String? = (this[key] as? JsonPrimitive)?.takeIf { it.isString }?.content

private fun JsonObject.finite(key: String): Double? =
    (this[key] as? JsonPrimitive)?.takeIf { !it.isString }?.content?.toDoubleOrNull()?.takeIf { it.isFinite() }

/** The path of an absolute http(s) URL; anything else is returned as it is. */
internal fun urlPath(fileUrl: String): String {
    val i = fileUrl.indexOf("://")
    if (i <= 0 || fileUrl.length == i + 3) return fileUrl
    val rest = fileUrl.substring(i + 3)
    val slash = rest.indexOfFirst { it == '/' || it == '?' || it == '#' }
    if (slash < 0) return ""
    return rest.substring(slash).substringBefore('?').substringBefore('#')
}

private val VIDEO_PATH = Regex("""\.(mp4|webm|mkv|mov|m4v|ogv)$""", RegexOption.IGNORE_CASE)

internal fun isVideoFile(fileUrl: String): Boolean = VIDEO_PATH.containsMatchIn(urlPath(fileUrl))

private val MEDIA_TYPES = listOf(
    ".mp4" to "video/mp4", ".m4v" to "video/mp4", ".webm" to "video/webm", ".ogv" to "video/ogg",
    ".ogg" to "video/ogg", ".mov" to "video/quicktime", ".mkv" to "video/x-matroska",
    ".gif" to "image/gif", ".apng" to "image/apng", ".webp" to "image/webp",
)

/** `mediaTypeForPath` of src/core/playable.cpp; empty for types the platform decides itself. */
internal fun mediaTypeForPath(path: String): String {
    val lower = path.lowercase()
    return MEDIA_TYPES.firstOrNull { lower.endsWith(it.first) }?.second ?: ""
}

/** [category] answers a tag's category for [SavedRow.source]; "unknown" when not cached. */
internal fun itemToPost(row: SavedRow, category: (source: String, name: String) -> String): LibraryPost {
    val snap = row.snapshot
    val names = (snap["tags"] as? JsonArray).orEmpty().mapNotNull { (it as? JsonPrimitive)?.takeIf { p -> p.isString }?.content }
    val fileUrl = snap.text("fileUrl").orEmpty()
    val availability = when {
        row.mediaState == "ready" -> Availability.Ready
        row.jobState == "failed" && row.jobError == "unavailable" -> Availability.Unavailable
        else -> Availability.Queued
    }
    return LibraryPost(
        id = row.id,
        remoteId = row.remoteId,
        rating = snap.text("rating")?.takeIf { it.isNotEmpty() },
        score = snap.finite("score"),
        fileSize = snap.finite("fileSize")?.takeIf { it >= 0 },
        postedAt = snap.finite("postedAt"),
        addedAt = row.addedAt.takeIf { it >= 0 },
        tags = names.map { TagRef(it, category(row.source, it)) },
        width = snap.finite("width")?.toInt() ?: 0,
        height = snap.finite("height")?.toInt() ?: 0,
        availability = availability,
        isVideo = isVideoFile(fileUrl),
        mediaType = mediaTypeForPath(urlPath(fileUrl)),
    )
}
