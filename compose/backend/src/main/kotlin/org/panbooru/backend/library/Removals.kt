package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.doubleOrNull
import kotlinx.serialization.json.longOrNull
import org.panbooru.store.exec
import org.panbooru.store.query
import java.io.File

/*
 * Undoable removals (favorite or album membership, or a whole album): a port of removal.cpp and
 * removeMemberships. At most one removal is open at a time; a new one replaces the previous, and
 * the items that no longer belong anywhere are purged then.
 *
 * None of the SQLiteConnection functions open a transaction: wrap them in one where atomicity
 * matters. The paths they return are media_objects.relative_path values; hand them to
 * [releaseFiles] after the transaction committed.
 */

const val REMOVAL_HOLD_MS = 60_000L

/** [kind] is "favorite" or "album"; [albumId] is empty for favorites. */
internal data class HeldMembership(
    val itemId: String,
    val kind: String,
    val albumId: String = "",
    val addedAt: Long,
    val imported: Int = 0,
)

/** The items whose memberships came back, and a deleted album that was put back. */
data class UndoResult(val itemIds: List<String>, val albumId: String?)

internal class UndoOutcome(val result: UndoResult?, val releasedPaths: List<String>)

internal fun SQLiteConnection.openRemoval(): String? =
    query("select id from removal_actions") { it.getText(0) }.firstOrNull()

/** Drops removals whose hold ended and purges items nothing references any more. */
internal fun SQLiteConnection.expireRemovals(now: Long): List<String> {
    val expired = query(
        "select removal_memberships.item_id from removal_memberships " +
            "join removal_actions on removal_actions.id = removal_memberships.action_id " +
            "where removal_actions.expires_at <= ?",
        now,
    ) { it.getText(0) }
    exec("delete from removal_actions where expires_at <= ?", now)
    return unretainedPaths(expired)
}

/**
 * Records [entries] as THE open removal (replacing the previous one). [album] is the row of a
 * deleted album (column to value), put back first on undo. Returns the files to release.
 */
internal fun SQLiteConnection.recordHold(entries: List<HeldMembership>, now: Long, album: JsonObject? = null): List<String> {
    val previous = query("select item_id from removal_memberships") { it.getText(0) }
    exec("delete from removal_actions")
    if (entries.isNotEmpty() || !album.isNullOrEmpty()) {
        val id = newId()
        exec(
            "insert into removal_actions (id, removed_at, expires_at, album) values (?, ?, ?, ?)",
            id, now, now + REMOVAL_HOLD_MS, if (album.isNullOrEmpty()) null else album.toString(),
        )
        for (e in entries) {
            exec(
                "insert or ignore into removal_memberships (action_id, item_id, kind, album_id, added_at, imported) " +
                    "values (?, ?, ?, ?, ?, ?)",
                id, e.itemId, e.kind, e.albumId.ifEmpty { null }, e.addedAt, e.imported,
            )
        }
    }
    val held = entries.mapTo(HashSet()) { it.itemId }
    return unretainedPaths(previous.filter { it !in held })
}

private class HeldRow(val itemId: String, val kind: String, val albumId: String, val addedAt: Long, val imported: Int)

private fun JsonPrimitive.sqlValue(): Any? = when {
    this is JsonNull -> null
    isString -> content
    else -> longOrNull ?: doubleOrNull ?: contentOrNull
}

/** Puts the memberships of removal [actionId] back; the result is null when it is unknown or expired. */
internal fun SQLiteConnection.undoRemoval(actionId: String, now: Long): UndoOutcome {
    val released = expireRemovals(now)
    val expiresAt = query("select expires_at from removal_actions where id = ?", actionId) { it.getLong(0) }.firstOrNull()
    if (expiresAt == null || now >= expiresAt) return UndoOutcome(null, released)

    val rows = query(
        "select item_id, kind, album_id, added_at, imported from removal_memberships where action_id = ?",
        actionId,
    ) { HeldRow(it.getText(0), it.getText(1), if (it.isNull(2)) "" else it.getText(2), it.getLong(3), it.getLong(4).toInt()) }

    // A deleted album comes back first, so its memberships below have somewhere to go.
    var restoredAlbum: String? = null
    val albumText = query("select album from removal_actions where id = ?", actionId) { if (it.isNull(0)) null else it.getText(0) }
        .firstOrNull()
    val album = albumText?.let { runCatching { Json.parseToJsonElement(it) as? JsonObject }.getOrNull() }
    val albumId = (album?.get("id") as? JsonPrimitive)?.contentOrNull.orEmpty()
    if (album != null && albumId.isNotEmpty() && !exists("select 1 from albums where id = ?", albumId)) {
        val columns = query("pragma table_info(albums)") { it.getText(1) }
        val names = columns.filter { album[it] is JsonPrimitive }
        val values = names.map { (album[it] as JsonPrimitive).sqlValue() }
        exec(
            "insert into albums (${names.joinToString(", ")}) values (${names.joinToString(", ") { "?" }})",
            *values.toTypedArray(),
        )
        restoredAlbum = albumId
    }
    val restored = sortedSetOf<String>()
    for (row in rows) {
        if (!exists("select 1 from saved_items where id = ?", row.itemId)) continue // purged by a later removal
        if (row.kind == "favorite") {
            exec(
                "insert into favorites (item_id, favorited_at, imported) values (?, ?, ?) on conflict (item_id) do nothing",
                row.itemId, row.addedAt, row.imported,
            )
        } else if (row.albumId.isNotEmpty()) {
            if (!exists("select 1 from albums where id = ?", row.albumId)) continue // the album was deleted meanwhile
            exec(
                "insert into album_items (album_id, item_id, added_at) values (?, ?, ?) on conflict (album_id, item_id) do nothing",
                row.albumId, row.itemId, row.addedAt,
            )
        } else {
            continue
        }
        restored.add(row.itemId)
    }
    exec("delete from removal_actions where id = ?", actionId)
    return UndoOutcome(UndoResult(restored.toList(), restoredAlbum), released)
}

/**
 * Purges items that are in no favorite and no album: jobs, snapshot and item rows, and the media
 * row when nothing else uses it. Returns the media files to delete.
 */
internal fun SQLiteConnection.unretainedPaths(itemIds: List<String>): List<String> {
    val paths = ArrayList<String>()
    for (itemId in itemIds.distinct()) {
        if (exists("select 1 from favorites where item_id = ?", itemId) ||
            exists("select 1 from album_items where item_id = ?", itemId)
        ) {
            continue
        }
        val item = query("select media_id from saved_items where id = ?", itemId) { if (it.isNull(0)) null else it.getText(0) }
        if (item.isEmpty()) continue
        val mediaId = item.first()
        exec("delete from jobs where item_id = ?", itemId)
        exec("delete from album_items where item_id = ?", itemId)
        exec("delete from favorites where item_id = ?", itemId)
        exec("delete from post_snapshots where item_id = ?", itemId)
        exec("update saved_items set media_id = null where id = ?", itemId)
        exec("delete from saved_items where id = ?", itemId)
        if (mediaId == null) continue
        if (exists("select 1 from saved_items where media_id = ?", mediaId)) continue
        val path = query("select relative_path from media_objects where id = ?", mediaId) {
            if (it.isNull(0)) "" else it.getText(0)
        }.firstOrNull().orEmpty()
        exec("delete from media_objects where id = ?", mediaId)
        if (path.isNotEmpty() && !path.startsWith("/") && !path.contains("..")) paths.add(path)
    }
    return paths
}

/** Deletes the files (relative paths; absolute or `..` paths are ignored) under [root]. */
internal fun releaseFiles(root: File, relativePaths: List<String>) {
    for (path in relativePaths) {
        if (path.isEmpty() || path.startsWith("/") || path.contains("..")) continue
        File(root, path).delete()
    }
}

private fun SQLiteConnection.exists(sql: String, vararg args: Any?): Boolean = query(sql, *args) { 1 }.isNotEmpty()

/**
 * Takes the favorite or album membership of [itemId] into the open removal. Returns the held
 * entry, or null when there is no such membership.
 */
internal fun SQLiteConnection.removeMembership(itemId: String, kind: String, albumId: String, now: Long): HeldMembership? {
    if (kind == "favorite") {
        val held = query("select favorited_at, imported from favorites where item_id = ?", itemId) {
            HeldMembership(itemId, kind, "", it.getLong(0), it.getLong(1).toInt())
        }.firstOrNull() ?: return null
        exec("delete from favorites where item_id = ?", itemId)
        return held
    }
    if (albumId.isEmpty()) return null
    val held = query("select added_at from album_items where album_id = ? and item_id = ?", albumId, itemId) {
        HeldMembership(itemId, kind, albumId, it.getLong(0))
    }.firstOrNull() ?: return null
    exec("delete from album_items where album_id = ? and item_id = ?", albumId, itemId)
    exec("update albums set updated_at = ? where id = ?", now, albumId)
    return held
}
