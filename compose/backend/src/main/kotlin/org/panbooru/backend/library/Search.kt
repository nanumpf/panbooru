package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import org.panbooru.core.library.MatchCandidate
import org.panbooru.core.library.collectionOrder
import org.panbooru.core.library.collectionSort
import org.panbooru.core.library.matchSavedPosts
import org.panbooru.core.library.md5FromFileUrl
import org.panbooru.store.query
import java.text.Collator
import java.util.Locale

// Port of search.cpp: local search over saved items (favorites or one album). Safe mode and the
// tag blacklist are not ported yet (M4 adds `safeOnly` and `blacklist` to SearchSpec).

/**
 * [ratings] are lowercase (general sensitive questionable explicit), empty = any. [media] uses the
 * labels "Images", "Animated images", "Videos"; empty or all three = any. [sort] falls back to
 * "Date added". [seed] salts "Random". [postedFromMs] and [postedToMs] bound the post's own
 * creation time, [from, to). [limit] < 0 means all.
 */
data class SearchSpec(
    val scope: Scope,
    val albumId: String? = null,
    val query: String = "",
    val ratings: List<String> = emptyList(),
    val media: List<String> = emptyList(),
    val sort: String = "Date added",
    val seed: Long = 0,
    val postedFromMs: Long? = null,
    val postedToMs: Long? = null,
    val excludeIds: List<String> = emptyList(),
    val offset: Int = 0,
    val limit: Int = -1,
) {
    enum class Scope { Favorites, Album }
}

internal class SearchResult(val rows: List<SavedRow>, val total: Int, val explanation: String)

data class TagSuggestion(val name: String, val count: Int, val category: String)

/** One page of a favorites list or album as the UI shows it. */
data class CollectionPage(
    val posts: List<LibraryPost>,
    val query: String,
    val searched: Boolean,
    val explanation: String,
    val sort: String,
)

private fun SearchSpec.Scope.timeColumn() =
    if (this == SearchSpec.Scope.Favorites) "favorites.favorited_at" else "album_items.added_at"

private fun SearchSpec.Scope.fromClause(): String = when (this) {
    SearchSpec.Scope.Favorites ->
        "favorites join saved_items on saved_items.id = favorites.item_id " +
            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id $SAVED_ITEM_JOINS"
    SearchSpec.Scope.Album ->
        "album_items join saved_items on saved_items.id = album_items.item_id " +
            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id $SAVED_ITEM_JOINS " +
            "where album_items.album_id = ?"
}

private val ANIMATED_PATH = Regex("""\.(gif|webp|apng)$""", RegexOption.IGNORE_CASE)
private val ALL_MEDIA = listOf("Images", "Animated images", "Videos")

private fun allowsMedia(selected: List<String>, fileUrl: String): Boolean {
    if (selected.isEmpty() || ALL_MEDIA.all { it in selected }) return true
    if (isVideoFile(fileUrl)) return "Videos" in selected
    if (ANIMATED_PATH.containsMatchIn(urlPath(fileUrl))) return "Animated images" in selected
    return "Images" in selected
}

private fun SavedRow.tagNames(): List<String> =
    (snapshot["tags"] as? JsonArray).orEmpty().mapNotNull { (it as? JsonPrimitive)?.takeIf { p -> p.isString }?.content }

private fun JsonObject.str(key: String): String = (this[key] as? JsonPrimitive)?.takeIf { it.isString }?.content.orEmpty()

/** A number, or a string that reads as one; null for anything else. */
private fun JsonObject.number(key: String): Double? {
    val p = this[key] as? JsonPrimitive ?: return null
    return p.content.toDoubleOrNull()
}

private fun JsonObject.finiteNumber(key: String): Double? {
    val p = this[key] as? JsonPrimitive ?: return null
    return if (p.isString) null else p.content.toDoubleOrNull()
}

private fun SQLiteConnection.loadRows(scope: SearchSpec.Scope, albumId: String?, sort: String, seed: Long): List<SavedRow> {
    val order = collectionOrder(collectionSort(sort), scope.timeColumn(), seed.toDouble())
    val sql = "select ${savedItemSelect(scope.timeColumn())} from ${scope.fromClause()} order by $order"
    return if (scope == SearchSpec.Scope.Album) {
        query(sql, albumId ?: "") { savedRowFromQuery(it) }
    } else {
        query(sql) { savedRowFromQuery(it) }
    }
}

internal fun SQLiteConnection.searchItems(spec: SearchSpec): SearchResult {
    val rows = loadRows(spec.scope, spec.albumId, spec.sort, spec.seed)
    val candidates = rows.map { row ->
        val snap = row.snapshot
        MatchCandidate(
            tags = row.tagNames(),
            rating = snap.str("rating"),
            score = snap.number("score"),
            width = snap.number("width"),
            height = snap.number("height"),
            id = snap.number("remoteId"),
            md5 = md5FromFileUrl(snap.str("fileUrl")),
        )
    }
    val matched = matchSavedPosts(candidates, spec.query, spec.ratings)
    val excluded = spec.excludeIds.toSet()
    val kept = ArrayList<SavedRow>()
    for (index in matched.indexes) {
        val row = rows[index]
        if (row.id in excluded) continue
        if (!allowsMedia(spec.media, row.snapshot.str("fileUrl"))) continue
        if (spec.postedFromMs != null || spec.postedToMs != null) {
            val at = row.snapshot.finiteNumber("postedAt") ?: continue
            if (spec.postedFromMs != null && at < spec.postedFromMs.toDouble()) continue
            if (spec.postedToMs != null && at >= spec.postedToMs.toDouble()) continue
        }
        kept.add(row)
    }
    val total = kept.size
    val from = spec.offset.coerceIn(0, total)
    val count = if (spec.limit < 0) total - from else minOf(spec.limit, total - from)
    return SearchResult(kept.subList(from, from + count).toList(), total, matched.explanation)
}

/** Rows to posts, with one cache lookup for every tag category. */
internal fun SQLiteConnection.presentItems(rows: List<SavedRow>): List<LibraryPost> {
    val names = rows.flatMapTo(LinkedHashSet()) { it.tagNames() }.toList()
    val categories = HashMap<String, String>()
    for (tag in readCachedTags("gelbooru", names)) categories[tag.name] = tag.category
    return rows.map { row ->
        itemToPost(row) { source, name -> if (source == "gelbooru") categories[name]?.takeIf { it.isNotEmpty() } ?: "unknown" else "unknown" }
    }
}

/** Items in a favorites list or album. */
internal fun SQLiteConnection.countItems(scope: SearchSpec.Scope, albumId: String? = null): Int =
    if (scope == SearchSpec.Scope.Favorites) {
        query("select count(*) from favorites") { it.getLong(0).toInt() }.first()
    } else {
        query("select count(*) from album_items where album_id = ?", albumId ?: "") { it.getLong(0).toInt() }.first()
    }

/**
 * Tags on posts of the scope that start with [pattern] (case-insensitive), most used first, then
 * alphabetical. Empty for a blank pattern. Categories come from the cache, "unknown" when absent.
 */
internal fun SQLiteConnection.suggestTags(scope: SearchSpec.Scope, albumId: String?, pattern: String): List<TagSuggestion> {
    val prefix = pattern.trim().lowercase()
    if (prefix.isEmpty()) return emptyList()
    val from = if (scope == SearchSpec.Scope.Favorites) {
        "favorites join saved_items on saved_items.id = favorites.item_id " +
            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id"
    } else {
        "album_items join saved_items on saved_items.id = album_items.item_id " +
            "join post_snapshots on post_snapshots.id = saved_items.snapshot_id where album_items.album_id = ?"
    }
    val sql = "select post_snapshots.snapshot from $from"
    val snapshots = if (scope == SearchSpec.Scope.Album) {
        query(sql, albumId ?: "") { it.getText(0) }
    } else {
        query(sql) { it.getText(0) }
    }
    val counts = HashMap<String, Int>()
    for (text in snapshots) {
        val names = SavedRow("", "", "", parseSnapshot(text), -1, "", "", "").tagNames()
        for (name in names.toSet()) if (name.lowercase().startsWith(prefix)) counts.merge(name, 1, Int::plus)
    }
    val collator = Collator.getInstance(Locale.US)
    val sorted = counts.entries.sortedWith(
        compareByDescending<Map.Entry<String, Int>> { it.value }
            .thenComparator { a, b -> collator.compare(a.key, b.key) }
            .thenBy { it.key },
    )
    val categories = readCachedTags("gelbooru", sorted.map { it.key }).associate { it.name to it.category }
    return sorted.map { TagSuggestion(it.key, it.value, categories[it.key] ?: "unknown") }
}
