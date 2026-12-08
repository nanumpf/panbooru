package org.panbooru.backend.library

import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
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
import org.panbooru.store.exec
import org.panbooru.store.transaction
import java.io.File

class RemovalsTest {
    @get:Rule
    val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb

    @Before
    fun setUp() {
        t = folder.libraryDb()
    }

    @After
    fun tearDown() = t.close()

    private suspend fun favorite(remoteId: String, file: String = "$remoteId.jpg"): String =
        ((t.library.addFavorite(SaveSource.Remote(testPost(remoteId, file))) as LibraryResult.Ok).value).itemId

    /** Gives [itemId] a ready media object backed by a real file under originals/. */
    private suspend fun withFile(itemId: String, name: String, mediaId: String = "m-$name"): File {
        val file = File(t.paths.originals, name).apply {
            parentFile!!.mkdirs()
            writeText("x")
        }
        t.db.write { c ->
            c.exec(
                "insert or ignore into media_objects (id, content_hash, relative_path, mime, byte_size, verified_at, state) " +
                    "values (?, ?, ?, 'image/jpeg', 1, 1, 'ready')",
                mediaId, "h-$mediaId", "originals/$name",
            )
            c.exec("update saved_items set media_id = ? where id = ?", mediaId, itemId)
        }
        return file
    }

    @Test
    fun removeFavoriteThenUndoRestoresTimestamp() = runBlocking {
        t.now = 5_000
        val id = favorite("1")
        t.db.write { it.exec("update favorites set favorited_at = 1234, imported = 1 where item_id = ?", id) }
        t.now = 6_000
        assertTrue(t.library.removeFavorite(id) is LibraryResult.Ok)
        assertEquals(0, t.count("select count(*) from favorites"))
        val removal = t.library.currentRemoval()!!
        t.now = 7_000
        val undo = (t.library.undoRemoval(removal) as LibraryResult.Ok).value
        assertEquals(listOf(id), undo.itemIds)
        assertNull(undo.albumId)
        assertEquals("1234", t.text("select favorited_at from favorites where item_id = ?", id))
        assertEquals("1", t.text("select imported from favorites where item_id = ?", id))
        assertNull(t.library.currentRemoval())
        assertEquals(0, t.count("select count(*) from removal_actions"))
    }

    @Test
    fun removeFavoriteOfMissingIsNotFound() = runBlocking {
        val r = t.library.removeFavorite("nope")
        assertEquals(LibraryResult.Failed.Code.NotFound, (r as LibraryResult.Failed).code)
    }

    @Test
    fun removeFavoriteEmitsDelta() = runBlocking {
        val id = favorite("9")
        val seen = mutableListOf<LibraryChange>()
        val job = launch(Dispatchers.Unconfined, CoroutineStart.UNDISPATCHED) {
            t.library.changes.collect { seen.add(it) }
        }
        t.library.removeFavorite(id)
        job.cancel()
        assertEquals(setOf(ChangeKind.Favorites, ChangeKind.Items), seen.single().kinds)
        assertEquals(listOf<LibraryDelta>(LibraryDelta.FavoriteRemoved(id, "9")), seen.single().deltas)
    }

    @Test
    fun secondRemovalReplacesFirst() = runBlocking {
        val a = favorite("1")
        val b = favorite("2")
        t.library.removeFavorite(a)
        val first = t.library.currentRemoval()!!
        t.library.removeFavorite(b)
        val second = t.library.currentRemoval()!!
        assertFalse(first == second)
        val r = t.library.undoRemoval(first)
        assertEquals(LibraryResult.Failed.Code.NotFound, (r as LibraryResult.Failed).code)
        // a was left orphaned by the replacement: purged with its snapshot and job.
        assertEquals(0, t.count("select count(*) from saved_items where id = '$a'"))
        assertEquals(0, t.count("select count(*) from post_snapshots where item_id = '$a'"))
        assertEquals(0, t.count("select count(*) from jobs where item_id = '$a'"))
        assertEquals(1, t.count("select count(*) from saved_items where id = '$b'"))
        assertTrue(t.library.undoRemoval(second) is LibraryResult.Ok)
        assertEquals(1, t.count("select count(*) from favorites where item_id = '$b'"))
    }

    @Test
    fun undoAfterHoldFails() = runBlocking {
        val id = favorite("1")
        t.library.removeFavorite(id)
        val removal = t.library.currentRemoval()!!
        t.now += REMOVAL_HOLD_MS + 1
        val r = t.library.undoRemoval(removal)
        assertEquals(LibraryResult.Failed.Code.NotFound, (r as LibraryResult.Failed).code)
        assertEquals(0, t.count("select count(*) from saved_items"))
        assertNull(t.library.currentRemoval())
    }

    @Test
    fun purgeDeletesUnsharedMediaFile() = runBlocking {
        val a = favorite("1")
        val b = favorite("2")
        val c = favorite("3")
        val d = favorite("4")
        val own = withFile(a, "own.jpg")
        val shared = withFile(b, "shared.jpg", "m-shared")
        withFile(c, "shared.jpg", "m-shared")
        withFile(d, "kept.jpg")
        t.library.removeFavorite(a)
        t.library.removeFavorite(b)
        // Removing a again as the open removal was replaced: a's media is released now.
        assertFalse(own.exists())
        assertEquals(0, t.count("select count(*) from media_objects where id = 'm-own.jpg'"))
        t.library.removeFavorite(c) // replaces b's removal; b purged but c still shares the file
        assertTrue(shared.exists())
        t.library.removeFavorite(d) // c purged: nothing uses the shared file any more
        assertFalse(shared.exists())
        assertTrue(File(t.paths.originals, "kept.jpg").exists())
    }

    @Test
    fun expiredHoldIsPurgedOnNextRemoval() = runBlocking {
        val a = favorite("1")
        val b = favorite("2")
        val file = withFile(a, "a.jpg")
        t.library.removeFavorite(a)
        t.now += REMOVAL_HOLD_MS
        t.library.expireRemovals()
        assertFalse(file.exists())
        assertEquals(0, t.count("select count(*) from saved_items where id = '$a'"))
        assertEquals(1, t.count("select count(*) from saved_items where id = '$b'"))
    }

    @Test
    fun releaseFilesIgnoresEscapes() {
        val outside = folder.newFile("outside.txt")
        val inside = File(folder.newFolder("root"), "originals/f.jpg").apply {
            parentFile!!.mkdirs()
            writeText("x")
        }
        val root = inside.parentFile!!.parentFile!!
        releaseFiles(root, listOf("../outside.txt", outside.absolutePath, "originals/../../outside.txt", ""))
        assertTrue(outside.exists())
        assertTrue(inside.exists())
        releaseFiles(root, listOf("originals/f.jpg"))
        assertFalse(inside.exists())
    }

    @Test
    fun albumDeleteHoldRestoresAlbumRowAndMembers() = runBlocking {
        val item = favorite("1")
        t.db.write { c ->
            c.exec("insert into albums (id, name, created_at, updated_at) values ('al', 'Trip', 10, 20)")
            c.exec("insert into album_items (album_id, item_id, added_at) values ('al', ?, 30)", item)
            c.transaction {
                val held = HeldMembership(item, "album", "al", 30)
                c.exec("delete from album_items where album_id = 'al'")
                c.exec("delete from albums where id = 'al'")
                c.recordHold(
                    listOf(held), 100,
                    kotlinx.serialization.json.buildJsonObject {
                        put("id", kotlinx.serialization.json.JsonPrimitive("al"))
                        put("name", kotlinx.serialization.json.JsonPrimitive("Trip"))
                        put("created_at", kotlinx.serialization.json.JsonPrimitive(10))
                        put("updated_at", kotlinx.serialization.json.JsonPrimitive(20))
                    },
                )
            }
        }
        t.now = 200
        val undo = (t.library.undoRemoval(t.library.currentRemoval()!!) as LibraryResult.Ok).value
        assertEquals("al", undo.albumId)
        assertEquals(listOf(item), undo.itemIds)
        assertEquals("Trip", t.text("select name from albums where id = 'al'"))
        assertEquals("30", t.text("select added_at from album_items where album_id = 'al'"))
    }
}
