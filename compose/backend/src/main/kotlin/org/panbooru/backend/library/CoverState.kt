package org.panbooru.backend.library

import androidx.sqlite.SQLiteConnection
import org.panbooru.store.exec
import org.panbooru.store.inChunks
import org.panbooru.store.query
import java.io.File

/*
 * Cover state shared by albums and saved searches (port of coverstate.cpp): four slots (primary
 * plus three supports), the manual lock `cover_saved`, `cover_auto_stopped`, and the preview files
 * `cover-previews/<itemId>.webp` for slots whose item is not in the library.
 */

internal enum class CoverTable(val table: String) { Albums("albums"), SavedSearches("saved_searches") }

/** The stored cover columns; [slotIds] always has four entries, null meaning empty. */
internal data class CoverColumns(val saved: Boolean, val autoStopped: Boolean, val slotIds: List<String?>)

/** One face of the fan: [hasPreview] says a preview file stands in when the item is not in the library. */
data class CoverFace(val itemId: String, val inLibrary: Boolean, val hasPreview: Boolean)

/** [source] is "album-membership" or "applied-query"; [faces] has four slots, null where empty. */
data class Cover(val source: String, val saved: Boolean, val autoStopped: Boolean, val faces: List<CoverFace?>)

internal const val COVER_SLOTS = 4

private val ID_WORD = Regex("[A-Za-z0-9_-]+")

internal fun coverPreviewFile(paths: LibraryPaths, itemId: String): File? =
    if (ID_WORD.matches(itemId)) File(paths.coverPreviews, "$itemId.webp").takeIf { it.exists() } else null

/** The ids among [ids] that exist in `saved_items`. */
internal fun SQLiteConnection.knownItems(ids: Collection<String>): Set<String> {
    val found = HashSet<String>()
    inChunks(ids.distinct(), 400) { chunk ->
        query("select id from saved_items where id in (${chunk.joinToString(",") { "?" }})", *chunk.toTypedArray()) { it.getText(0) }
            .forEach { found.add(it) }
    }
    return found
}

/**
 * The cover of an album or saved search. A manual cover or any stored slot shows the stored slots;
 * otherwise the first items fill the faces. [known] are the item ids present in the library.
 */
internal fun presentCover(
    cover: CoverColumns,
    source: String,
    firstItems: List<String>,
    known: Set<String>,
    paths: LibraryPaths,
): Cover {
    fun face(id: String) = CoverFace(id, id in known, coverPreviewFile(paths, id) != null)
    val useStored = cover.saved || cover.slotIds.any { it != null }
    val faces = if (useStored) {
        cover.slotIds.map { it?.let(::face) }
    } else {
        List(COVER_SLOTS) { firstItems.getOrNull(it)?.let(::face) }
    }
    return Cover(source, cover.saved, cover.autoStopped, faces)
}

/** Stores [slotIds] as the manual cover (which stops automatic updates) and bumps `updated_at`. */
internal fun SQLiteConnection.writeManualCover(table: CoverTable, id: String, slotIds: List<String?>, now: Long) {
    exec(
        "update ${table.table} set cover_saved = 1, cover_primary = ?, cover_support_1 = ?, " +
            "cover_support_2 = ?, cover_support_3 = ?, updated_at = ? where id = ?",
        slotIds[0], slotIds[1], slotIds[2], slotIds[3], now, id,
    )
}

/** Ids that albums, saved searches or the open removal's deleted album show on a cover. */
private fun SQLiteConnection.referencedCoverIds(): Set<String> {
    val ids = HashSet<String>()
    for (table in CoverTable.entries) {
        query("select cover_primary, cover_support_1, cover_support_2, cover_support_3 from ${table.table}") { st ->
            for (i in 0 until COVER_SLOTS) if (!st.isNull(i)) ids.add(st.getText(i))
        }
    }
    // A deleted album can still be undone: its previews stay until the hold ends.
    for (text in query("select album from removal_actions where album is not null") { it.getText(0) }) {
        val row = parseSnapshot(text)
        for (column in listOf("cover_primary", "cover_support_1", "cover_support_2", "cover_support_3")) {
            (row[column] as? kotlinx.serialization.json.JsonPrimitive)?.takeIf { it.isString }?.let { ids.add(it.content) }
        }
    }
    return ids
}

/** Removes preview files that no cover references (nor a pending cover write holds). Run it on a connection, file work follows. */
internal fun SQLiteConnection.releaseUnreferencedCoverPreviews(paths: LibraryPaths) {
    val files = paths.coverPreviews.listFiles { f -> f.isFile && (f.extension == "webp" || f.extension == "png") } ?: return
    if (files.isEmpty()) return
    // Holds are read before the references: a hold released before this snapshot belongs to a
    // cover write that committed before the references are read, so one of the two keeps the file.
    val held = paths.previewHolds.keys.toSet()
    val referenced = referencedCoverIds()
    paths.afterReferencedQuery()
    for (f in files) {
        val id = f.nameWithoutExtension
        if (id !in referenced && id !in held) f.delete()
    }
}

/** Keeps the previews of [ids] from the sweep until [releasePreviews]. */
internal fun LibraryPaths.holdPreviews(ids: Collection<String>) {
    for (id in ids) previewHolds.merge(id, 1, Int::plus)
}

internal fun LibraryPaths.releasePreviews(ids: Collection<String>) {
    for (id in ids) previewHolds.computeIfPresent(id) { _, n -> if (n <= 1) null else n - 1 }
}
