package org.panbooru.backend.library

import androidx.sqlite.SQLITE_DATA_FLOAT
import androidx.sqlite.SQLITE_DATA_INTEGER
import androidx.sqlite.SQLITE_DATA_NULL
import androidx.sqlite.SQLiteConnection
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import org.panbooru.core.library.parseCoverSlots
import org.panbooru.core.library.readAlbumName
import org.panbooru.store.exec
import org.panbooru.store.query

/*
 * Albums: a port of album.cpp, the album half of albumdeps.cpp and albumservice.cpp, without safe
 * mode and the tag blacklist. None of the SQLiteConnection functions open a transaction; the
 * facade (`Library`) wraps each write in one.
 */

private const val ALBUM_SOURCE = "album-membership"
private const val NOT_FOUND = "Album was not found"
private const val NAME_INVALID = "Album name is invalid"

data class Album(
    val id: String,
    val name: String,
    val createdAt: Long,
    val updatedAt: Long,
    val itemCount: Int,
    val pinned: Boolean,
    val pinOrder: Int?,
    val temporaryOpen: Boolean,
    val cover: Cover,
    /** Orders the sidebar's temporary albums, newest first. */
    internal val temporaryOpenedAt: Long? = null,
)

/** The albums in the sidebar: temporary ones newest opened first, pinned ones in pin order. */
data class AlbumSidebar(val temporary: List<Album>, val pinned: List<Album>)

data class AlbumCollection(val albums: List<Album>, val sidebar: AlbumSidebar)

data class AlbumPage(val album: Album, val page: CollectionPage)

private fun albumMissing() = LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, NOT_FOUND)

private fun badRequest(message: String) = LibraryResult.Failed(LibraryResult.Failed.Code.BadRequest, message)

private class AlbumRow(
    val id: String,
    val name: String,
    val createdAt: Long,
    val updatedAt: Long,
    val pinned: Boolean,
    val pinOrder: Int?,
    val temporary: Boolean,
    val temporaryOpenedAt: Long?,
    val cover: CoverColumns,
)

private const val ALBUM_SELECT =
    "select id, name, created_at, updated_at, pinned, pin_order, temporary_open, temporary_opened_at, " +
        "cover_saved, cover_primary, cover_support_1, cover_support_2, cover_support_3, cover_auto_stopped from albums"

private fun androidx.sqlite.SQLiteStatement.albumRow() = AlbumRow(
    id = getText(0),
    name = getText(1),
    createdAt = getLong(2),
    updatedAt = getLong(3),
    pinned = getLong(4) == 1L,
    pinOrder = if (isNull(5)) null else getLong(5).toInt(),
    temporary = getLong(6) == 1L,
    temporaryOpenedAt = if (isNull(7)) null else getLong(7),
    cover = CoverColumns(
        saved = getLong(8) == 1L,
        autoStopped = getLong(13) == 1L,
        slotIds = (9..12).map { if (isNull(it)) null else getText(it) },
    ),
)

internal fun SQLiteConnection.albumExists(id: String): Boolean =
    query("select 1 from albums where id = ?", id) { 1 }.isNotEmpty()

/** The item ids of an album, in the order they were added. */
internal fun SQLiteConnection.albumMemberIds(albumId: String): List<String> = query(
    "select album_items.item_id from album_items join saved_items on saved_items.id = album_items.item_id " +
        "where album_items.album_id = ? order by album_items.added_at, saved_items.id",
    albumId,
) { it.getText(0) }

/** The albums (or just [onlyId]), newest update first. */
private fun SQLiteConnection.loadAlbums(paths: LibraryPaths, onlyId: String?): List<Album> {
    val rows = if (onlyId == null) {
        query("$ALBUM_SELECT order by updated_at desc, id") { it.albumRow() }
    } else {
        query("$ALBUM_SELECT where id = ? order by updated_at desc, id", onlyId) { it.albumRow() }
    }
    if (rows.isEmpty()) return emptyList()

    val counts = HashMap<String, Int>()
    val firstItems = HashMap<String, MutableList<String>>()
    val countSql = "select album_id, count(*) from album_items"
    val firstSql = "select album_items.album_id, album_items.item_id from album_items " +
        "join saved_items on saved_items.id = album_items.item_id"
    val countRows = if (onlyId == null) {
        query("$countSql group by album_id") { it.getText(0) to it.getLong(1).toInt() }
    } else {
        query("$countSql where album_id = ? group by album_id", onlyId) { it.getText(0) to it.getLong(1).toInt() }
    }
    countRows.forEach { (id, n) -> counts[id] = n }
    val firstRows = if (onlyId == null) {
        query("$firstSql order by album_items.added_at, saved_items.id") { it.getText(0) to it.getText(1) }
    } else {
        query("$firstSql where album_items.album_id = ? order by album_items.added_at, saved_items.id", onlyId) {
            it.getText(0) to it.getText(1)
        }
    }
    for ((album, item) in firstRows) {
        val list = firstItems.getOrPut(album) { ArrayList() }
        if (list.size < COVER_SLOTS) list.add(item)
    }

    val known = knownItems(rows.flatMap { r -> r.cover.slotIds.filterNotNull() } + firstItems.values.flatten())
    return rows.map { row ->
        Album(
            id = row.id,
            name = row.name,
            createdAt = row.createdAt,
            updatedAt = row.updatedAt,
            itemCount = counts[row.id] ?: 0,
            pinned = row.pinned,
            pinOrder = if (row.pinned) row.pinOrder else null,
            temporaryOpen = row.temporary,
            cover = presentCover(row.cover, ALBUM_SOURCE, firstItems[row.id].orEmpty(), known, paths),
            temporaryOpenedAt = if (row.temporary) row.temporaryOpenedAt else null,
        )
    }
}

private fun sidebarFor(albums: List<Album>): AlbumSidebar = AlbumSidebar(
    temporary = albums.filter { it.temporaryOpen }
        .sortedWith(compareByDescending<Album> { it.temporaryOpenedAt ?: 0L }.thenBy { it.id }),
    pinned = albums.filter { it.pinned }.sortedWith(compareBy<Album> { it.pinOrder ?: 0 }.thenBy { it.id }),
)

internal fun SQLiteConnection.listAlbumCollection(paths: LibraryPaths): AlbumCollection {
    releaseUnreferencedCoverPreviews(paths)
    val albums = loadAlbums(paths, null)
    return AlbumCollection(albums, sidebarFor(albums))
}

internal fun SQLiteConnection.readAlbum(paths: LibraryPaths, id: String): Album? = loadAlbums(paths, id).firstOrNull()

private fun SQLiteConnection.albumResult(paths: LibraryPaths, id: String): LibraryResult<Album> =
    readAlbum(paths, id)?.let { LibraryResult.Ok(it) } ?: albumMissing()

private fun SQLiteConnection.placement(paths: LibraryPaths): LibraryResult<AlbumSidebar> =
    LibraryResult.Ok(sidebarFor(loadAlbums(paths, null)))

internal fun SQLiteConnection.createAlbum(paths: LibraryPaths, rawName: String, now: Long): LibraryResult<Album> {
    val name = readAlbumName(rawName) ?: return badRequest(NAME_INVALID)
    val id = newId()
    exec("insert into albums (id, name, created_at, updated_at, show_in_safe_mode) values (?, ?, ?, ?, 0)", id, name, now, now)
    return albumResult(paths, id)
}

internal fun SQLiteConnection.renameAlbum(paths: LibraryPaths, id: String, rawName: String, now: Long): LibraryResult<Album> {
    val name = readAlbumName(rawName) ?: return badRequest(NAME_INVALID)
    if (!albumExists(id)) return albumMissing()
    exec("update albums set name = ?, updated_at = ? where id = ?", name, now, id)
    return albumResult(paths, id)
}

internal fun SQLiteConnection.pinAlbum(
    paths: LibraryPaths,
    id: String,
    pinned: Boolean,
    position: Int?,
    keepOpen: Boolean,
    now: Long,
): LibraryResult<AlbumSidebar> {
    if (position != null && (position < 0 || position > 1_000_000_000)) return badRequest("Pin state is invalid")
    if (!albumExists(id)) return albumMissing()
    if (pinned) {
        val ids = query("select id from albums where pinned = 1 and id != ? order by pin_order, id", id) { it.getText(0) }.toMutableList()
        ids.add(minOf(position ?: 0, ids.size), id)
        ids.forEachIndexed { order, albumId ->
            exec("update albums set pinned = 1, pin_order = ?, temporary_open = 0, temporary_opened_at = null where id = ?", order, albumId)
        }
    } else {
        exec("update albums set pinned = 0, pin_order = null where id = ?", id)
        if (keepOpen) exec("update albums set temporary_open = 1, temporary_opened_at = ? where id = ?", now, id)
        query("select id from albums where pinned = 1 order by pin_order, id") { it.getText(0) }.forEachIndexed { order, albumId ->
            exec("update albums set pin_order = ? where id = ?", order, albumId)
        }
    }
    return placement(paths)
}

internal fun SQLiteConnection.openTemporaryAlbum(paths: LibraryPaths, id: String, now: Long): LibraryResult<AlbumSidebar> {
    val row = query("$ALBUM_SELECT where id = ?", id) { it.albumRow() }.firstOrNull() ?: return albumMissing()
    if (!row.pinned && !row.temporary) {
        exec("update albums set temporary_open = 1, temporary_opened_at = ? where id = ?", now, id)
    }
    return placement(paths)
}

internal fun SQLiteConnection.closeTemporaryAlbum(paths: LibraryPaths, id: String): LibraryResult<AlbumSidebar> {
    if (!albumExists(id)) return albumMissing()
    exec("update albums set temporary_open = 0, temporary_opened_at = null where id = ?", id)
    return placement(paths)
}

/** Saves a manual cover. [slots] are four item ids or nulls (blank counts as null), all members of the album. */
internal fun SQLiteConnection.saveAlbumCover(paths: LibraryPaths, id: String, slots: List<String?>, now: Long): LibraryResult<Album> {
    if (!albumExists(id)) return albumMissing()
    val parsed = parseCoverSlots(JsonArray(slots.map { if (it.isNullOrEmpty()) JsonNull else JsonPrimitive(it) }))
        ?: return badRequest("Cover is invalid")
    val members = albumMemberIds(id).toSet()
    if (parsed.any { it != null && it !in members }) return badRequest("Cover image is not in this album")
    writeManualCover(CoverTable.Albums, id, parsed, now)
    return albumResult(paths, id)
}

/** The row of album [id] as column to value, kept by a removal so undo restores it exactly. */
internal fun SQLiteConnection.albumRowJson(id: String): JsonObject? = prepare("select * from albums where id = ?").use { st ->
    st.bindText(1, id)
    if (!st.step()) return null
    JsonObject(
        (0 until st.getColumnCount()).associate { i ->
            st.getColumnName(i) to when (st.getColumnType(i)) {
                SQLITE_DATA_NULL -> JsonNull
                SQLITE_DATA_INTEGER -> JsonPrimitive(st.getLong(i))
                SQLITE_DATA_FLOAT -> JsonPrimitive(st.getDouble(i))
                else -> JsonPrimitive(st.getText(i))
            }
        },
    )
}

/**
 * Deletes album [id]: the row and its memberships become the open removal. Returns the removal's
 * id and the files to release, or null when the album is unknown.
 */
internal fun SQLiteConnection.deleteAlbum(id: String, now: Long): Pair<String, List<String>>? {
    val row = albumRowJson(id) ?: return null
    val expired = expireRemovals(now)
    val held = query("select item_id, added_at from album_items where album_id = ?", id) {
        HeldMembership(it.getText(0), "album", id, it.getLong(1))
    }
    exec("delete from album_items where album_id = ?", id)
    exec("delete from albums where id = ?", id)
    val released = recordHold(held, now, row)
    return openRemoval()!! to (expired + released)
}

internal fun SQLiteConnection.albumMemberships(itemId: String?, remoteId: String?): List<Pair<String, String>> {
    val byItem = !itemId.isNullOrEmpty()
    if (!byItem && remoteId.isNullOrEmpty()) return emptyList()
    val where = if (byItem) "saved_items.id = ?" else "saved_items.source = 'gelbooru' and saved_items.remote_id = ?"
    return query(
        "select album_items.album_id, album_items.item_id from album_items " +
            "join saved_items on saved_items.id = album_items.item_id " +
            "join albums on albums.id = album_items.album_id where $where",
        if (byItem) itemId else remoteId,
    ) { it.getText(0) to it.getText(1) }
}

/** Adds an item already in the library to the album as it is: no re-save, no metadata dedupe. */
internal fun SQLiteConnection.addLibraryItemToAlbum(itemId: String, albumId: String, now: Long): LibraryResult<SaveResult> {
    val state = query(
        "select coalesce(media_objects.state, '') from saved_items " +
            "left join media_objects on media_objects.id = saved_items.media_id where saved_items.id = ?",
        itemId,
    ) { it.getText(0) }.firstOrNull() ?: return badRequest("Post metadata is invalid")
    exec("insert into album_items (album_id, item_id, added_at) values (?, ?, ?) on conflict (album_id, item_id) do nothing", albumId, itemId, now)
    val added = query("select changes()") { it.getLong(0) }.first() > 0
    if (added) exec("update albums set updated_at = ? where id = ?", now, albumId)
    return LibraryResult.Ok(SaveResult(itemId, "album", if (state == "ready") "ready" else "queued", added))
}
