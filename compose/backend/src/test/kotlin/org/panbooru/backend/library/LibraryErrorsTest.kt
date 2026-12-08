package org.panbooru.backend.library

import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.backend.Log
import org.panbooru.core.library.AppliedSearch
import org.panbooru.core.library.fromQuery
import org.panbooru.store.exec
import java.io.File

/** A broken database (here: tables gone) is a Failed result or an empty lookup, never a throw. */
class LibraryErrorsTest {
    @get:Rule
    val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb
    private val defaultSink = Log.sink
    private val logged = mutableListOf<String>()

    @Before
    fun setUp() {
        t = folder.libraryDb()
        Log.sink = { _, message -> synchronized(logged) { logged += message } }
    }

    @After
    fun tearDown() {
        Log.sink = defaultSink
        t.close()
    }

    private fun internal(r: LibraryResult<*>, message: String) {
        val failed = r as LibraryResult.Failed
        assertEquals(LibraryResult.Failed.Code.Internal, failed.code)
        assertEquals(message, failed.message)
    }

    private suspend fun drop(vararg tables: String) = t.db.write { c ->
        c.exec("pragma foreign_keys = off")
        for (table in tables) c.exec("drop table $table")
    }

    @Test
    fun writesOnABrokenDatabaseFail() = runBlocking {
        val album = (t.library.createAlbum("Cats") as LibraryResult.Ok).value
        val item = (t.library.addFavorite(SaveSource.Remote(testPost("1"))) as LibraryResult.Ok).value.itemId
        drop("favorites", "album_items", "removal_actions", "saved_searches", "albums")
        internal(t.library.addFavorite(SaveSource.Remote(testPost("2"))), "Favorites could not be updated.")
        internal(t.library.removeFavorite(item), "Post could not be removed")
        internal(t.library.undoRemoval("nope"), "Could not undo")
        internal(t.library.createAlbum("Dogs"), "Album could not be created")
        internal(t.library.renameAlbum(album.id, "Dogs"), "Album could not be renamed")
        internal(t.library.pinAlbum(album.id, true, null, false), "Album could not be updated")
        internal(t.library.deleteAlbum(album.id), "Album could not be deleted")
        internal(t.library.addAlbumItem(album.id, SaveSource.Item(item)), "Album could not be updated")
        internal(t.library.removeAlbumItem(album.id, item), "Album could not be updated")
        internal(t.library.setAlbumCover(album.id, listOf(item, null, null, null)), "Cover could not be saved")
        internal(t.library.albumPage(album.id, "", ""), READ_FAILED)
        internal(t.library.createSavedSearch(AppliedSearch.fromQuery("cat"), "search", null), "Search could not be saved")
        internal(t.library.deleteSavedSearch("x"), "Saved search could not be deleted")
        internal(t.library.listSavedSearches("", ""), READ_FAILED)
        internal(t.library.getSavedSearch("x"), READ_FAILED)
        internal(t.library.favoritesPage("", ""), READ_FAILED)
        internal(t.library.listAlbums(), READ_FAILED)
        assertNull(t.library.currentRemoval())
        t.library.expireRemovals()
        assertTrue(logged.isNotEmpty())
        // Only the exception's class name and SQLite result code (1, SQLITE_ERROR): never SQL text or values.
        assertTrue(logged.toString(), logged.all { it == "Library error: SQLiteException (code 1)" })
    }

    @Test
    fun lookupsOnABrokenDatabaseAreEmpty() = runBlocking {
        val item = (t.library.addFavorite(SaveSource.Remote(testPost("1"))) as LibraryResult.Ok).value.itemId
        drop("favorites", "album_items", "albums", "saved_searches")
        assertEquals(emptyMap<String, String>(), t.library.favoriteIds(listOf("1")))
        assertTrue(t.library.albumPosts("a").isEmpty())
        assertTrue(t.library.albumMemberships(item, "1").isEmpty())
        assertTrue(t.library.favoriteSuggestions("so").isEmpty())
        assertNull(t.library.matchSavedSearch(AppliedSearch.fromQuery("cat")))
        assertTrue(logged.toString(), logged.all { it == "Library error: SQLiteException (code 1)" })
    }

    @Test
    fun sqliteCodeIsTheLeadingNumberOnly() {
        assertEquals(11, sqliteCode(Exception("Error code: 11, message: database disk image is malformed")))
        assertNull(sqliteCode(Exception("no such table: favorites")))
        assertNull(sqliteCode(Exception()))
    }

    @Test
    fun expireRemovalsReleasesExpiredFiles() = runBlocking {
        val item = (t.library.addFavorite(SaveSource.Remote(testPost("1"))) as LibraryResult.Ok).value.itemId
        val file = File(t.paths.originals, "1.jpg").apply { parentFile!!.mkdirs(); writeText("x") }
        t.db.write { c ->
            c.exec(
                "insert into media_objects (id, content_hash, relative_path, mime, byte_size, verified_at, state) " +
                    "values ('m1', 'h1', 'originals/1.jpg', 'image/jpeg', 1, 1, 'ready')",
            )
            c.exec("update saved_items set media_id = 'm1' where id = ?", item)
        }
        t.library.removeFavorite(item)
        t.now += REMOVAL_HOLD_MS + 1
        t.library.expireRemovals()
        assertFalse(file.exists())
        assertEquals(0, t.count("select count(*) from removal_actions"))
    }
}
