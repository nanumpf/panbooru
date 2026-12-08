package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import androidx.sqlite.SQLiteStatement
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonPrimitive
import org.panbooru.core.library.AppliedSearch
import org.panbooru.core.library.MEDIA_CHOICES
import org.panbooru.core.library.RATING_CHOICES
import org.panbooru.core.library.SAVED_SEARCH_TYPES
import org.panbooru.core.library.SORT_CHOICES
import org.panbooru.core.library.parseCoverSlots
import org.panbooru.core.library.readSavedSearchName
import org.panbooru.core.library.readSavedSearchType
import org.panbooru.core.library.readStoredList
import org.panbooru.store.exec
import org.panbooru.store.query

/*
 * Saved searches: a port of saved.cpp and the saved-search half of albumservice.cpp, without safe
 * mode. None of the SQLiteConnection functions open a transaction; the facade (`Library`) wraps
 * each write in one.
 */

private const val SAVED_SOURCE = "applied-query"

data class SavedSearch(
    val id: String,
    val name: String,
    val type: String,
    val applied: AppliedSearch,
    val cover: Cover,
    val createdAt: Long,
    val updatedAt: Long,
)

private fun savedMissing() = LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Saved search was not found")

private fun savedBad(message: String) = LibraryResult.Failed(LibraryResult.Failed.Code.BadRequest, message)

private class SavedSearchRow(
    val id: String,
    val name: String,
    val type: String,
    val applied: AppliedSearch,
    val createdAt: Long,
    val updatedAt: Long,
    val cover: CoverColumns,
)

private const val SAVED_SELECT =
    "select id, name, type, query, rating, media, sort, posted_from, posted_to, created_at, updated_at, " +
        "cover_saved, cover_primary, cover_support_1, cover_support_2, cover_support_3, cover_auto_stopped from saved_searches"

private fun SQLiteStatement.savedSearchRow(): SavedSearchRow {
    val sortStored = getText(6)
    val typeStored = getText(2)
    return SavedSearchRow(
        id = getText(0),
        name = getText(1),
        type = if (typeStored in SAVED_SEARCH_TYPES) typeStored else "search",
        applied = AppliedSearch(
            query = getText(3),
            rating = readStoredList(getText(4), RATING_CHOICES),
            media = readStoredList(getText(5), MEDIA_CHOICES),
            sort = if (sortStored in SORT_CHOICES) sortStored else "Newest",
            postedFrom = getText(7),
            postedTo = getText(8),
        ),
        createdAt = getLong(9),
        updatedAt = getLong(10),
        cover = CoverColumns(
            saved = getLong(11) == 1L,
            autoStopped = getLong(16) == 1L,
            slotIds = (12..15).map { if (isNull(it)) null else getText(it) },
        ),
    )
}

/** The JSON text Qt writes into a list column: a compact array of the choice strings. */
private fun jsonList(list: List<String>): String = JsonArray(list.map(::JsonPrimitive)).toString()

private fun SQLiteConnection.presentSaved(paths: LibraryPaths, rows: List<SavedSearchRow>): List<SavedSearch> {
    val known = knownItems(rows.flatMap { it.cover.slotIds.filterNotNull() })
    return rows.map {
        SavedSearch(it.id, it.name, it.type, it.applied, presentCover(it.cover, SAVED_SOURCE, emptyList(), known, paths), it.createdAt, it.updatedAt)
    }
}

internal fun SQLiteConnection.listSavedSearches(paths: LibraryPaths, q: String, type: String): List<SavedSearch> {
    releaseUnreferencedCoverPreviews(paths)
    val needle = q.trim().lowercase()
    val rows = query("$SAVED_SELECT order by updated_at desc, created_at desc, id") { it.savedSearchRow() }
        .filter { type.isEmpty() || it.type == type }
        .filter { needle.isEmpty() || it.name.lowercase().contains(needle) }
    return presentSaved(paths, rows)
}

internal fun SQLiteConnection.readSavedSearch(paths: LibraryPaths, id: String): SavedSearch? =
    presentSaved(paths, query("$SAVED_SELECT where id = ?", id) { it.savedSearchRow() }).firstOrNull()

private const val APPLIED_WHERE =
    " where query = ? and rating = ? and media = ? and sort = ? and posted_from = ? and posted_to = ?"

private fun appliedArgs(a: AppliedSearch): Array<Any?> =
    arrayOf(a.query, jsonList(a.rating), jsonList(a.media), a.sort, a.postedFrom, a.postedTo)

internal fun SQLiteConnection.matchSavedSearch(paths: LibraryPaths, applied: AppliedSearch): SavedSearch? =
    presentSaved(paths, query("$SAVED_SELECT$APPLIED_WHERE", *appliedArgs(applied)) { it.savedSearchRow() }).firstOrNull()

internal fun SQLiteConnection.createSavedSearch(
    paths: LibraryPaths,
    applied: AppliedSearch,
    rawType: String,
    rawName: String?,
    now: Long,
): LibraryResult<SavedSearch> {
    val type = readSavedSearchType(JsonPrimitive(rawType), absent = rawType.isEmpty())
    if (!type.ok) return savedBad("Saved search type is invalid")
    val named = readSavedSearchName(rawName?.let(::JsonPrimitive), absent = rawName == null)
    if (!named.ok) return savedBad("Saved search name is invalid")
    val name = named.name ?: applied.query.ifEmpty { "All posts" }
    val existing = query("select id from saved_searches$APPLIED_WHERE", *appliedArgs(applied)) { it.getText(0) }.firstOrNull()
    if (existing != null) {
        return LibraryResult.Failed(LibraryResult.Failed.Code.Conflict, "A saved search already matches this applied query", existing)
    }
    val id = newId()
    exec(
        "insert into saved_searches (id, name, type, query, rating, media, sort, posted_from, posted_to, cover_saved, " +
            "created_at, updated_at) values (?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?, ?)",
        id, name, type.type ?: "search", *appliedArgs(applied), now, now,
    )
    return readSavedSearch(paths, id)?.let { LibraryResult.Ok(it) } ?: savedMissing()
}

internal fun SQLiteConnection.updateSavedSearch(
    paths: LibraryPaths,
    id: String,
    rawName: String?,
    rawType: String?,
    now: Long,
): LibraryResult<SavedSearch> {
    val type = readSavedSearchType(rawType?.let(::JsonPrimitive), absent = rawType.isNullOrEmpty())
    if (!type.ok) return savedBad("Saved search type is invalid")
    val named = readSavedSearchName(rawName?.let(::JsonPrimitive), absent = rawName == null)
    if (!named.ok) return savedBad("Saved search name is invalid")
    val current = query("select name, type from saved_searches where id = ?", id) { it.getText(0) to it.getText(1) }
        .firstOrNull() ?: return savedMissing()
    if (named.name == null && type.type == null) return savedBad("Saved search update is invalid")
    exec(
        "update saved_searches set name = ?, type = ?, updated_at = ? where id = ?",
        named.name ?: current.first, type.type ?: current.second, now, id,
    )
    return readSavedSearch(paths, id)?.let { LibraryResult.Ok(it) } ?: savedMissing()
}

/** Deletes saved search [id]; true when a row went. */
/** Deletes the row only: the caller sweeps cover previews once the transaction has committed. */
internal fun SQLiteConnection.deleteSavedSearch(id: String): Boolean {
    exec("delete from saved_searches where id = ?", id)
    return query("select changes()") { it.getLong(0) }.first() > 0
}

/** Saves a manual cover; slots are remote post ids of the applied query, not library members. */
internal fun SQLiteConnection.saveSavedSearchCover(paths: LibraryPaths, id: String, slots: List<String?>, now: Long): LibraryResult<SavedSearch> {
    if (query("select 1 from saved_searches where id = ?", id) { 1 }.isEmpty()) return savedMissing()
    val parsed = parseCoverSlots(JsonArray(slots.map { if (it.isNullOrEmpty()) JsonNull else JsonPrimitive(it) }))
        ?: return savedBad("Cover is invalid")
    writeManualCover(CoverTable.SavedSearches, id, parsed, now)
    return readSavedSearch(paths, id)?.let { LibraryResult.Ok(it) } ?: savedMissing()
}
