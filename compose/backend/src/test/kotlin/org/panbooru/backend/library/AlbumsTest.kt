package org.panbooru.backend.library

import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.store.exec
import org.panbooru.store.query
import java.io.File

class AlbumsTest {
    @get:Rule
    val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb

    @Before
    fun setUp() {
        t = folder.libraryDb()
    }

    @After
    fun tearDown() = t.close()

    private fun <T> ok(r: LibraryResult<T>): T = (r as LibraryResult.Ok).value

    private fun code(r: LibraryResult<*>) = (r as LibraryResult.Failed).code

    private suspend fun album(name: String = "A") = ok(t.library.createAlbum(name))

    private suspend fun addTo(albumId: String, remoteId: String): String =
        ok(t.library.addAlbumItem(albumId, SaveSource.Remote(testPost(remoteId, "$remoteId.jpg")))).itemId

    @Test
    fun createRejectsBlankAndLongNames() = runBlocking {
        for (bad in listOf("", "   ", "x".repeat(81))) {
            assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.createAlbum(bad)))
        }
        assertEquals(0, t.count("select count(*) from albums"))
        val created = ok(t.library.createAlbum("  " + "y".repeat(80) + "  "))
        assertEquals("y".repeat(80), created.name)
        assertEquals("y".repeat(80), t.text("select name from albums where id = ?", created.id))
        assertEquals(0, created.itemCount)
        assertFalse(created.pinned)
        assertEquals("0", t.text("select show_in_safe_mode from albums where id = ?", created.id))
    }

    @Test
    fun renameTrimsAndRejects() = runBlocking {
        val a = album("Old")
        t.now = 2_000
        assertEquals("New", ok(t.library.renameAlbum(a.id, " New ")).name)
        assertEquals(2_000, ok(t.library.renameAlbum(a.id, "New")).updatedAt)
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.renameAlbum(a.id, " ")))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.renameAlbum("nope", "x")))
    }

    @Test
    fun pinOrderAndPosition() = runBlocking {
        val a = album("a")
        val b = album("b")
        val c = album("c")
        ok(t.library.pinAlbum(a.id, true, null, false))
        ok(t.library.pinAlbum(b.id, true, null, false))
        // b went to the front; c at position 1 lands between b and a
        val side = ok(t.library.pinAlbum(c.id, true, 1, false))
        assertEquals(listOf(b.id, c.id, a.id), side.pinned.map { it.id })
        assertEquals(listOf(0, 1, 2), side.pinned.map { it.pinOrder })
        val first = ok(t.library.pinAlbum(a.id, true, 0, false))
        assertEquals(listOf(a.id, b.id, c.id), first.pinned.map { it.id })
        // a position past the end appends
        assertEquals(listOf(b.id, c.id, a.id), ok(t.library.pinAlbum(a.id, true, 99, false)).pinned.map { it.id })

        t.now = 5_000
        val after = ok(t.library.pinAlbum(c.id, false, null, true))
        assertEquals(listOf(b.id, a.id), after.pinned.map { it.id })
        assertEquals(listOf(0, 1), after.pinned.map { it.pinOrder })
        assertEquals(listOf(c.id), after.temporary.map { it.id })
        assertNull(after.temporary.single().pinOrder)

        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.pinAlbum(a.id, true, -1, false)))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.pinAlbum("nope", true, null, false)))
    }

    @Test
    fun temporaryAlbumsOpenNewestFirstAndClose() = runBlocking {
        val a = album("a")
        val b = album("b")
        t.now = 3_000
        ok(t.library.openTemporaryAlbum(a.id))
        t.now = 4_000
        val side = ok(t.library.openTemporaryAlbum(b.id))
        assertEquals(listOf(b.id, a.id), side.temporary.map { it.id })
        // pinning an open album takes it off the temporary list; opening a pinned one does nothing
        ok(t.library.pinAlbum(a.id, true, null, false))
        assertEquals(listOf(b.id), ok(t.library.openTemporaryAlbum(a.id)).temporary.map { it.id })
        assertEquals(emptyList<String>(), ok(t.library.closeTemporaryAlbum(b.id)).temporary.map { it.id })
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.closeTemporaryAlbum("nope")))
    }

    @Test
    fun manualCoverRequiresMembers() = runBlocking {
        val a = album()
        val inAlbum = addTo(a.id, "1")
        val other = ok(t.library.addFavorite(SaveSource.Remote(testPost("2", "2.jpg")))).itemId
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.setAlbumCover(a.id, listOf(other, null, null, null))))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.setAlbumCover(a.id, listOf(null, null, null, null))))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.setAlbumCover(a.id, listOf(inAlbum, inAlbum, null, null))))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.setAlbumCover(a.id, listOf(inAlbum))))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.setAlbumCover("nope", listOf(inAlbum, null, null, null))))
        assertEquals("0", t.text("select cover_saved from albums where id = ?", a.id))

        t.now = 9_000
        val set = ok(t.library.setAlbumCover(a.id, listOf(null, inAlbum, null, null)))
        assertTrue(set.cover.saved)
        assertEquals(9_000, set.updatedAt)
        assertNull(set.cover.faces[0])
        assertEquals(CoverFace(inAlbum, inLibrary = true, hasPreview = false), set.cover.faces[1])
        assertEquals("1", t.text("select cover_saved from albums where id = ?", a.id))
        assertEquals(inAlbum, t.text("select cover_support_1 from albums where id = ?", a.id))
    }

    @Test
    fun coverFallsBackToFirstItemsUntilStored() = runBlocking {
        val a = album()
        assertEquals(listOf(null, null, null, null), a.cover.faces)
        val ids = (1..5).map { t.now += 10; addTo(a.id, "$it") }
        val shown = ok(t.library.albumPage(a.id, "", "Date added")).album
        assertFalse(shown.cover.saved)
        assertEquals("album-membership", shown.cover.source)
        assertEquals(ids.take(4), shown.cover.faces.map { it!!.itemId })
        assertEquals(5, shown.itemCount)

        // a stored slot (even without the manual lock) shows the stored slots only
        t.db.write { it.exec("update albums set cover_primary = ? where id = ?", ids[4], a.id) }
        val stored = t.library.listAlbums().albums.single().cover
        assertEquals(listOf(ids[4], null, null, null), stored.faces.map { it?.itemId })
    }

    @Test
    fun coverFaceReportsPreviewFilesForItemsOutsideTheLibrary() = runBlocking {
        val a = album()
        val gone = "ghost-item"
        File(t.paths.coverPreviews, "$gone.webp").apply { parentFile!!.mkdirs() }.writeText("x")
        t.db.write { it.exec("update albums set cover_saved = 1, cover_primary = ? where id = ?", gone, a.id) }
        val face = t.library.listAlbums().albums.single().cover.faces[0]
        assertEquals(CoverFace(gone, inLibrary = false, hasPreview = true), face)
    }

    @Test
    fun listAlbumsReleasesUnreferencedPreviews() = runBlocking {
        val a = album()
        val used = File(t.paths.coverPreviews, "used.webp").apply { parentFile!!.mkdirs() }.also { it.writeText("x") }
        val stray = File(t.paths.coverPreviews, "stray.webp").also { it.writeText("x") }
        t.db.write { it.exec("update albums set cover_saved = 1, cover_primary = 'used' where id = ?", a.id) }
        t.library.listAlbums()
        assertTrue(used.exists())
        assertFalse(stray.exists())
    }

    @Test
    fun removeAlbumItemUndo() = runBlocking {
        val a = album()
        t.now = 2_000
        val item = addTo(a.id, "1")
        assertEquals(2_000, t.library.listAlbums().albums.single().updatedAt)
        t.now = 3_000
        assertTrue(t.library.removeAlbumItem(a.id, item) is LibraryResult.Ok)
        assertEquals(0, t.count("select count(*) from album_items"))
        // a removed item that nothing else holds stays during the hold
        assertEquals(1, t.count("select count(*) from saved_items"))
        val removal = t.library.currentRemoval()!!
        t.now = 4_000
        val undo = ok(t.library.undoRemoval(removal))
        assertEquals(listOf(item), undo.itemIds)
        assertNull(undo.albumId)
        assertEquals(1, t.count("select count(*) from album_items"))
        assertEquals("2000", t.text("select added_at from album_items where item_id = ?", item))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.removeAlbumItem(a.id, "nope")))
    }

    @Test
    fun removalPurgesAlbumOnlyItemAfterHold() = runBlocking {
        val a = album()
        val item = addTo(a.id, "1")
        assertTrue(t.library.removeAlbumItem(a.id, item) is LibraryResult.Ok)
        t.now += REMOVAL_HOLD_MS + 1
        t.library.expireRemovals()
        assertEquals(0, t.count("select count(*) from saved_items"))
    }

    @Test
    fun deleteAlbumKeepsSharedItemsAndUndoes() = runBlocking {
        val a = album("Gone")
        ok(t.library.pinAlbum(a.id, true, null, false))
        val shared = addTo(a.id, "1")
        val only = addTo(a.id, "2")
        t.library.addFavorite(SaveSource.Item(shared))
        ok(t.library.setAlbumCover(a.id, listOf(only, shared, null, null)))
        val rowBefore = t.text("select cover_primary || '/' || cover_support_1 || '/' || cover_saved || '/' || pinned || '/' || pin_order || '/' || created_at || '/' || updated_at || '/' || name from albums")

        t.now = 10_000
        val removal = ok(t.library.deleteAlbum(a.id))
        assertEquals(0, t.count("select count(*) from albums"))
        assertEquals(0, t.count("select count(*) from album_items"))
        assertEquals(removal, t.library.currentRemoval())
        assertEquals(2, t.count("select count(*) from saved_items"))

        val undo = ok(t.library.undoRemoval(removal))
        assertEquals(a.id, undo.albumId)
        assertEquals(listOf(only, shared).sorted(), undo.itemIds)
        assertEquals(rowBefore, t.text("select cover_primary || '/' || cover_support_1 || '/' || cover_saved || '/' || pinned || '/' || pin_order || '/' || created_at || '/' || updated_at || '/' || name from albums"))
        assertEquals(2, t.count("select count(*) from album_items"))

        // deleted again and left alone: the album-only item is purged after the hold, the favorite stays
        t.now = 20_000
        ok(t.library.deleteAlbum(a.id))
        t.now = 20_000 + REMOVAL_HOLD_MS + 1
        t.library.expireRemovals()
        assertEquals(listOf(shared), t.db.read { c -> c.query("select id from saved_items") { it.getText(0) } })
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.undoRemoval(removal)))
        assertEquals(0, t.count("select count(*) from albums"))
    }

    @Test
    fun deleteAlbumHoldsCoverPreviewsUntilTheHoldEnds() = runBlocking {
        val a = album()
        val preview = File(t.paths.coverPreviews, "far-away.webp").apply { parentFile!!.mkdirs() }.also { it.writeText("x") }
        t.db.write { it.exec("update albums set cover_saved = 1, cover_primary = 'far-away' where id = ?", a.id) }
        val removal = ok(t.library.deleteAlbum(a.id))
        t.library.listAlbums()
        assertTrue(preview.exists())
        ok(t.library.undoRemoval(removal))
        assertEquals(CoverFace("far-away", inLibrary = false, hasPreview = true), t.library.listAlbums().albums.single().cover.faces[0])
        ok(t.library.deleteAlbum(a.id))
        t.now += REMOVAL_HOLD_MS + 1
        t.library.expireRemovals()
        t.library.listAlbums()
        assertFalse(preview.exists())
    }

    @Test
    fun deleteUnknownAlbumIsNotFound() = runBlocking {
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.deleteAlbum("nope")))
    }

    @Test
    fun addedAtOrdering() = runBlocking {
        val a = album()
        t.now = 100
        val first = addTo(a.id, "1")
        t.now = 300
        val third = addTo(a.id, "3")
        t.now = 200
        val second = addTo(a.id, "2")
        // "Date added" lists the latest addition first; the cover fan takes the earliest ones
        assertEquals(listOf(third, second, first), t.library.albumPosts(a.id).map { it.id })
        assertEquals(listOf(300L, 200L, 100L), t.library.albumPosts(a.id).map { it.addedAt })
        val page = ok(t.library.albumPage(a.id, "", "Date added"))
        assertEquals(listOf(third, second, first), page.page.posts.map { it.id })
        assertEquals(listOf(first, second, third), page.album.cover.faces.take(3).map { it!!.itemId })
    }

    @Test
    fun addAlbumItemReportsNewMembershipsOnly() = runBlocking {
        val a = album()
        val hooked = mutableListOf<String>()
        t.library.onAlbumItemAdded = { hooked.add(it) }
        val first = ok(t.library.addAlbumItem(a.id, SaveSource.Remote(testPost("1"))))
        assertTrue(first.added)
        assertEquals("album", first.membership)
        val again = ok(t.library.addAlbumItem(a.id, SaveSource.Item(first.itemId)))
        assertFalse(again.added)
        assertEquals(first.itemId, again.itemId)
        assertEquals(listOf(a.id), hooked)
        assertEquals(1, t.count("select count(*) from album_items"))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.addAlbumItem("nope", SaveSource.Remote(testPost("2")))))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.addAlbumItem("nope", SaveSource.Item(first.itemId))))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.addAlbumItem(a.id, SaveSource.Item("missing"))))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.addAlbumItem(a.id, SaveSource.Remote(testPost("3").copy(fileUrl = "")))))
        assertEquals(1, hooked.size)
    }

    @Test
    fun addAlbumItemEmitsDelta() = runBlocking {
        val a = album()
        val seen = mutableListOf<LibraryChange>()
        val job = launch(Dispatchers.Unconfined, CoroutineStart.UNDISPATCHED) { t.library.changes.collect { seen.add(it) } }
        val added = ok(t.library.addAlbumItem(a.id, SaveSource.Remote(testPost("1"))))
        assertEquals(listOf(LibraryDelta.AlbumItemAdded(a.id, added.itemId)), seen.last().deltas)
        assertTrue(ChangeKind.Albums in seen.last().kinds)
        job.cancel()
    }

    @Test
    fun membershipsAndSuggestionsAndPage() = runBlocking {
        val a = album("a")
        val b = album("b")
        val item = addTo(a.id, "7")
        addTo(b.id, "7")
        addTo(a.id, "8")
        val byItem = t.library.albumMemberships(item, null).sortedBy { it.first }
        assertEquals(listOf(a.id to item, b.id to item).sortedBy { it.first }, byItem)
        assertEquals(byItem, t.library.albumMemberships(null, "7").sortedBy { it.first })
        assertEquals(emptyList<Pair<String, String>>(), t.library.albumMemberships(null, null))

        val suggestions = t.library.albumSuggestions(a.id, "so")
        assertEquals(listOf(TagSuggestion("solo", 2, "unknown")), suggestions)
        assertEquals(emptyList<TagSuggestion>(), t.library.albumSuggestions("nope", "so"))

        val page = ok(t.library.albumPage(a.id, "solo", "Date added"))
        assertEquals(2, page.page.posts.size)
        assertTrue(page.page.searched)
        assertEquals(2, page.album.itemCount)
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.albumPage("nope", "", "")))
        assertNotNull(t.library.listAlbums().albums.firstOrNull { it.id == b.id })
    }
}
