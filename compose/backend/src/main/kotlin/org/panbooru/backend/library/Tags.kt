package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import org.panbooru.store.exec
import org.panbooru.store.inChunks
import org.panbooru.store.query
import org.panbooru.store.transaction

// Port of tags.cpp: the source_tags category cache.

data class TagCategory(val name: String, val category: String, val count: Int)

data class CachedTag(val name: String, val category: String, val count: Int, val fetchedAt: Long)

internal fun SQLiteConnection.refreshTagCategories(source: String, tags: List<TagCategory>, now: Long) {
    transaction {
        for (tag in tags) {
            if (tag.name.isEmpty()) continue
            exec(
                "insert into source_tags (source, name, category, count, fetched_at) values (?, ?, ?, ?, ?) " +
                    "on conflict (source, name) do update set category = excluded.category, " +
                    "count = excluded.count, fetched_at = excluded.fetched_at",
                source, tag.name, tag.category, tag.count, now,
            )
        }
    }
}

internal fun SQLiteConnection.readCachedTags(source: String, names: List<String>): List<CachedTag> {
    val out = ArrayList<CachedTag>()
    inChunks(names, 200) { chunk ->
        out += query(
            "select name, category, count, fetched_at from source_tags " +
                "where source = ? and name in (${chunk.joinToString(",") { "?" }})",
            source, *chunk.toTypedArray(),
        ) { CachedTag(it.getText(0), it.getText(1), it.getLong(2).toInt(), it.getLong(3)) }
    }
    return out
}

/** Every tag name in the stored snapshots of [source], sorted. */
internal fun SQLiteConnection.savedTagNames(source: String): List<String> {
    val names = HashSet<String>()
    query("select snapshot from post_snapshots where source = ?", source) { it.getText(0) }.forEach { text ->
        val snap = runCatching { Json.parseToJsonElement(text) as? JsonObject }.getOrNull() ?: return@forEach
        for (tag in snap["tags"] as? JsonArray ?: return@forEach) {
            val p = tag as? JsonPrimitive ?: continue
            if (p.isString && p.content.isNotEmpty()) names.add(p.content)
        }
    }
    return names.sorted()
}
