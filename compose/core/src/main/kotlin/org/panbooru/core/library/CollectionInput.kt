package org.panbooru.core.library

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import java.time.DateTimeException
import java.time.LocalDate

// Input parsing for albums and saved searches. Port of src/backend/library/collectioninput.cpp.

const val QUERY_LIMIT = 2000
const val NAME_LIMIT = 2000
const val ALBUM_NAME_LIMIT = 80
const val SLOT_LIMIT = 200

val RATING_CHOICES: List<String> = listOf("General", "Sensitive", "Questionable", "Explicit")
val MEDIA_CHOICES: List<String> = listOf("Images", "Animated images", "Videos")
val SORT_CHOICES: List<String> = listOf("Newest", "Oldest", "Highest score", "Random")
val SAVED_SEARCH_TYPES: List<String> = listOf("search", "artist", "character")

data class AppliedSearch(
    val query: String,
    val rating: List<String>,
    val media: List<String>,
    val sort: String,
    /** `YYYY-MM-DD`; empty means open. */
    val postedFrom: String = "",
    val postedTo: String = "",
) {
    companion object
}

/**
 * The Explore query with no filters: all ratings, all media, newest first. It goes through
 * [readAppliedSearch] so the two never diverge; a query over [QUERY_LIMIT] is cut to fit.
 */
fun AppliedSearch.Companion.fromQuery(q: String): AppliedSearch {
    val body = JsonObject(mapOf("query" to JsonPrimitive(qtTrim(q).take(QUERY_LIMIT))))
    return (readAppliedSearch(body) as AppliedParse.Ok).applied
}

sealed interface AppliedParse {
    data class Ok(val applied: AppliedSearch) : AppliedParse
    data class Invalid(val message: String) : AppliedParse
}

/** [type] is null when the field was absent. */
data class TypeParse(val ok: Boolean, val type: String? = null)

/** [name] is null when the field was absent. */
data class NameParse(val ok: Boolean, val name: String? = null)

private fun JsonElement?.stringOrNull(): String? = (this as? JsonPrimitive)?.takeIf { it.isString }?.content

/** `readChoiceList`: null means invalid; a missing value means "all". */
private fun readChoiceList(value: JsonElement?, allowed: List<String>): List<String>? {
    if (value == null) return allowed
    if (value !is JsonArray) return null
    val chosen = ArrayList<String>()
    for (item in value) {
        val text = qtTrim(item.stringOrNull() ?: return null)
        val match = allowed.firstOrNull { it.equals(text, ignoreCase = true) } ?: return null
        if (match !in chosen) chosen.add(match)
    }
    if (chosen.isEmpty() || chosen.size == allowed.size) return allowed
    return allowed.filter { it in chosen }
}

private val CIVIL_DATE = Regex("(\\d{4})-(\\d{2})-(\\d{2})")

private fun isCivilDate(value: String): Boolean {
    val m = CIVIL_DATE.matchEntire(value) ?: return false
    val year = m.groupValues[1].toInt()
    // JavaScript maps years 0-99 to 1900-1999, so such days never round-trip there.
    if (year < 100) return false
    return try {
        LocalDate.of(year, m.groupValues[2].toInt(), m.groupValues[3].toInt())
        true
    } catch (_: DateTimeException) {
        false
    }
}

/** Validates and normalizes a request body into an applied search. */
fun readAppliedSearch(body: JsonElement?): AppliedParse {
    fun fail(message: String) = AppliedParse.Invalid(message)
    if (body !is JsonObject) return fail("Applied query is invalid")
    val query = qtTrim(body["query"].stringOrNull() ?: return fail("Applied query is invalid"))
    if (query.length > QUERY_LIMIT) return fail("Applied query is invalid")
    val rating = readChoiceList(body["rating"] ?: body["ratings"], RATING_CHOICES) ?: return fail("Rating is invalid")
    val media = readChoiceList(body["media"], MEDIA_CHOICES) ?: return fail("Media is invalid")

    var sort = "Newest"
    val sortValue = body["sort"]
    if (sortValue != null) {
        val text = qtTrim(sortValue.stringOrNull() ?: return fail("Sort is invalid"))
        sort = SORT_CHOICES.firstOrNull { it.equals(text, ignoreCase = true) } ?: return fail("Sort is invalid")
    }

    val days = arrayOf("", "")
    arrayOf("postedFrom", "postedTo").forEachIndexed { i, key ->
        val value = body[key] ?: return@forEachIndexed
        val day = value.stringOrNull() ?: return fail("Posted dates are invalid")
        if (day.isNotEmpty() && !isCivilDate(day)) return fail("Posted dates are invalid")
        days[i] = day
    }
    if (days[0].isNotEmpty() && days[1].isNotEmpty() && days[0] > days[1]) return fail("Posted dates are invalid")
    return AppliedParse.Ok(AppliedSearch(query, rating, media, sort, days[0], days[1]))
}

/** A stored JSON list column; anything unreadable means "all choices". */
fun readStoredList(stored: String, allowed: List<String>): List<String> {
    val parsed = try {
        Json.parseToJsonElement(stored)
    } catch (_: Exception) {
        return allowed
    }
    if (parsed !is JsonArray) return allowed
    return readChoiceList(parsed, allowed) ?: allowed
}

/** Absent means ok with a null type; otherwise a case-insensitive trimmed match. */
fun readSavedSearchType(value: JsonElement?, absent: Boolean): TypeParse {
    if (absent || value == null) return TypeParse(true, null)
    val text = qtTrim(value.stringOrNull() ?: return TypeParse(false))
    val type = SAVED_SEARCH_TYPES.firstOrNull { it.equals(text, ignoreCase = true) } ?: return TypeParse(false)
    return TypeParse(true, type)
}

fun readSavedSearchName(value: JsonElement?, absent: Boolean): NameParse {
    if (absent || value == null) return NameParse(true, null)
    val name = qtTrim(value.stringOrNull() ?: return NameParse(false))
    if (name.isEmpty() || name.length > NAME_LIMIT) return NameParse(false)
    return NameParse(true, name)
}

/** An album name trimmed as Qt does; null when it is empty or longer than [ALBUM_NAME_LIMIT]. */
fun readAlbumName(raw: String): String? = qtTrim(raw).takeIf { it.isNotEmpty() && it.length <= ALBUM_NAME_LIMIT }

private val SLOT_ID = Regex("[A-Za-z0-9_-]+")

/**
 * Four slots `[itemId|null x4]`: slot 0 is the primary, ids distinct, at least one set. Entries may
 * be `{itemId}` objects. Null when invalid; unset slots are null.
 */
fun parseCoverSlots(input: JsonElement?): List<String?>? {
    if (input !is JsonArray || input.size != 4) return null
    val slots = ArrayList<String?>()
    for (entry in input) {
        val raw = if (entry is JsonObject && entry.containsKey("itemId")) entry["itemId"]!! else entry
        if (raw is JsonNull) {
            slots.add(null)
            continue
        }
        val id = qtTrim(raw.stringOrNull() ?: return null)
        if (id.isEmpty() || id.length > SLOT_LIMIT || !SLOT_ID.matches(id)) return null
        slots.add(id)
    }
    val ids = slots.filterNotNull()
    if (ids.isEmpty() || ids.toSet().size != ids.size) return null
    return slots
}

fun bookmarkLabel(type: String): String = when (type) {
    "artist" -> "Save artist"
    "character" -> "Save character"
    else -> "Save search"
}
