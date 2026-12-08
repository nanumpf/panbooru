package org.panbooru.backend.library

import org.junit.rules.TemporaryFolder
import org.panbooru.core.library.PostMetadata
import org.panbooru.store.Database
import org.panbooru.store.OpenResult
import org.panbooru.store.query
import java.io.File

/** A temp library with a clock the test sets. */
class LibraryTestDb(dir: File) {
    var now = 1_000L
    val paths = LibraryPaths(dir)
    val db: Database = (Database.open(paths.database) as OpenResult.Ok).db
    val library = Library(db, paths) { now }

    suspend fun count(sql: String): Long = db.read { c -> c.query(sql) { it.getLong(0) }.first() }

    suspend fun text(sql: String, vararg args: Any?): String? = db.read { c -> c.query(sql, *args) { it.getText(0) }.firstOrNull() }

    fun close() = db.close()
}

fun testPost(remoteId: String, file: String = "a.jpg", tags: List<String> = listOf("solo", "1girl")) = PostMetadata(
    remoteId = remoteId,
    tags = tags,
    width = 800.0,
    height = 600.0,
    fileUrl = "https://img4.gelbooru.com/images/aa/bb/$file?x=1",
    rating = "general",
    score = 5.0,
)

fun TemporaryFolder.libraryDb() = LibraryTestDb(newFolder())

/** [Library.listAlbums] on a database that works. */
suspend fun Library.albums(): AlbumCollection = (listAlbums() as LibraryResult.Ok).value

/** [Library.favoritesPage] on a database that works. */
suspend fun Library.favorites(query: String, sort: String): CollectionPage = (favoritesPage(query, sort) as LibraryResult.Ok).value
