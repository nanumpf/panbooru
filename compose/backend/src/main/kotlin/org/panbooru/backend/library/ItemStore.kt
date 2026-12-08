package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import org.panbooru.core.library.HASH_VERSION
import org.panbooru.core.library.PostMetadata
import org.panbooru.core.library.canonicalFileUrl
import org.panbooru.core.library.enrichedSnapshot
import org.panbooru.core.library.metadataHash
import org.panbooru.core.library.snapshotJson
import org.panbooru.core.library.validMetadata
import org.panbooru.store.exec
import org.panbooru.store.query
import org.panbooru.store.transaction
import java.util.UUID

// Port of the save paths of itemstore.cpp. Callers run these on the writer thread.

private const val INVALID_POST = "Post metadata is invalid"

internal fun newId(): String = UUID.randomUUID().toString()

private fun invalidPost() = LibraryResult.Failed(LibraryResult.Failed.Code.BadRequest, INVALID_POST)

private class ItemRef(val id: String, val mediaId: String?)

/** Appends fields a stored snapshot lacks (never overwrites). */
private fun SQLiteConnection.enrichSnapshot(itemId: String, snapshotId: String, metadata: PostMetadata) {
    val text = query("select snapshot from post_snapshots where id = ?", snapshotId) { it.getText(0) }
        .firstOrNull() ?: return
    val updated = enrichedSnapshot(text, metadata) ?: return
    exec("update post_snapshots set snapshot = ? where id = ? and item_id = ?", updated, snapshotId, itemId)
}

/** The item with [m]'s hash (enriched), or a new one. The caller owns the transaction. */
private fun SQLiteConnection.ensureItem(m: PostMetadata, now: Long): ItemRef {
    val hash = metadataHash(m)
    val found = query("select id, snapshot_id, media_id from saved_items where metadata_hash = ?", hash) {
        Triple(it.getText(0), it.getText(1), if (it.isNull(2)) null else it.getText(2))
    }.firstOrNull()
    if (found != null) {
        enrichSnapshot(found.first, found.second, m)
        return ItemRef(found.first, found.third)
    }
    val id = newId()
    val snapshotId = newId()
    exec(
        "insert into saved_items (id, metadata_hash, hash_version, saved_at, snapshot_id, source, remote_id, " +
            "media_id, retention_state) values (?, ?, ?, ?, ?, ?, ?, null, 'retained')",
        id, hash, HASH_VERSION, now, snapshotId, m.source, m.remoteId,
    )
    exec(
        "insert into post_snapshots (id, item_id, snapshot, source, remote_id, fetched_at) values (?, ?, ?, ?, ?, ?)",
        snapshotId, id, snapshotJson(m), m.source, m.remoteId, now,
    )
    return ItemRef(id, null)
}

private fun SQLiteConnection.ensureOriginalJob(itemId: String, fileUrl: String) {
    val dedup = "original:$itemId"
    if (query("select 1 from jobs where dedup_key = ?", dedup) { 1 }.isNotEmpty()) return
    exec(
        "insert into jobs (id, kind, item_id, dedup_key, state, attempts, next_attempt_at, lease_until, " +
            "progress, error, file_url, expected_hash) " +
            "values (?, 'original', ?, ?, 'queued', 0, null, null, 0, null, ?, null)",
        newId(), itemId, dedup, canonicalFileUrl(fileUrl),
    )
}

private fun SQLiteConnection.originalState(mediaId: String?): String {
    if (mediaId.isNullOrEmpty()) return "queued"
    val state = query("select state from media_objects where id = ?", mediaId) { it.getText(0) }.firstOrNull()
    return if (state == "ready") "ready" else "queued"
}

/** The metadata of the post stored for [itemId], or null when it is gone or its snapshot is unusable. */
internal fun SQLiteConnection.metadataFromItem(itemId: String): PostMetadata? {
    val text = query(
        "select post_snapshots.snapshot from saved_items join post_snapshots on " +
            "post_snapshots.id = saved_items.snapshot_id where saved_items.id = ?",
        itemId,
    ) { it.getText(0) }.firstOrNull() ?: return null
    val s = parseSnapshot(text)
    fun string(key: String) = (s[key] as? JsonPrimitive)?.takeIf { it.isString }?.content
    fun number(key: String) =
        (s[key] as? JsonPrimitive)?.takeIf { !it.isString }?.content?.toDoubleOrNull()?.takeIf { it.isFinite() }
    val remoteId = string("remoteId") ?: return null
    val fileUrl = string("fileUrl") ?: return null
    val width = number("width") ?: return null
    val height = number("height") ?: return null
    return PostMetadata(
        source = string("source") ?: "gelbooru",
        remoteId = remoteId,
        tags = (s["tags"] as? JsonArray).orEmpty().mapNotNull { (it as? JsonPrimitive)?.takeIf { p -> p.isString }?.content },
        width = width,
        height = height,
        fileUrl = fileUrl,
        previewUrl = string("previewUrl").orEmpty(),
        rating = string("rating").orEmpty(),
        score = number("score"),
        fileSize = number("fileSize"),
        postedAt = number("postedAt"),
    )
}

/** Stores the item and queues its original download, without any membership. */
internal fun SQLiteConnection.ensureSavedItem(m: PostMetadata, now: Long): LibraryResult<SaveResult> {
    if (!validMetadata(m)) return invalidPost()
    return LibraryResult.Ok(
        transaction {
            val item = ensureItem(m, now)
            ensureOriginalJob(item.id, m.fileUrl)
            SaveResult(item.id, "", originalState(item.mediaId))
        },
    )
}

internal fun SQLiteConnection.saveFavorite(
    m: PostMetadata,
    now: Long,
    favoritedAt: Long? = null,
    imported: Boolean = false,
): LibraryResult<SaveResult> {
    if (!validMetadata(m)) return invalidPost()
    return LibraryResult.Ok(
        transaction {
            val item = ensureItem(m, now)
            exec(
                "insert into favorites (item_id, favorited_at, imported) values (?, ?, ?) on conflict do nothing",
                item.id, favoritedAt ?: now, if (imported) 1 else 0,
            )
            ensureOriginalJob(item.id, m.fileUrl)
            SaveResult(item.id, "favorite", originalState(item.mediaId))
        },
    )
}

internal fun SQLiteConnection.saveAlbumMembership(m: PostMetadata, albumId: String, now: Long): LibraryResult<SaveResult> {
    if (!validMetadata(m)) return invalidPost()
    if (query("select 1 from albums where id = ?", albumId) { 1 }.isEmpty()) {
        return LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "Album was not found")
    }
    return LibraryResult.Ok(
        transaction {
            val item = ensureItem(m, now)
            exec(
                "insert into album_items (album_id, item_id, added_at) values (?, ?, ?) on conflict do nothing",
                albumId, item.id, now,
            )
            val added = query("select changes()") { it.getLong(0) }.first() > 0
            if (added) exec("update albums set updated_at = ? where id = ?", now, albumId)
            ensureOriginalJob(item.id, m.fileUrl)
            SaveResult(item.id, "album", originalState(item.mediaId), added)
        },
    )
}
