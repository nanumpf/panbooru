package org.panbooru.backend.library

import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.core.library.AppliedSearch
import org.panbooru.core.library.MEDIA_CHOICES
import org.panbooru.core.library.RATING_CHOICES
import org.panbooru.core.library.fromQuery
import org.panbooru.store.exec
import org.panbooru.store.query
import java.io.File

class SavedSearchesTest {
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

    @Test
    fun fromQueryIsAllRatingsAllMediaNewest() {
        val a = AppliedSearch.fromQuery("  cat ears  ")
        assertEquals(AppliedSearch("cat ears", RATING_CHOICES, MEDIA_CHOICES, "Newest"), a)
    }

    @Test
    fun createUsesQueryAsNameOrAllPosts() = runBlocking {
        val named = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("blue_sky"), "search", null))
        assertEquals("blue_sky", named.name)
        assertEquals("search", named.type)
        assertEquals("applied-query", named.cover.source)
        assertEquals(1_000L, named.createdAt)
        val all = ok(t.library.createSavedSearch(AppliedSearch.fromQuery(""), "artist", null))
        assertEquals("All posts", all.name)
        assertEquals("artist", all.type)
        val custom = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("x"), "", "  Mine  "))
        assertEquals("Mine", custom.name)
        assertEquals("search", custom.type)
        assertEquals("", t.text("select posted_from from saved_searches where id = ?", custom.id))
        assertEquals("0", t.text("select cover_unsafe from saved_searches where id = ?", custom.id))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.createSavedSearch(AppliedSearch.fromQuery("y"), "search", "   ")))
    }

    @Test
    fun duplicateAppliedIsConflictWithMatchId() = runBlocking {
        val first = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("dup"), "search", null))
        val again = t.library.createSavedSearch(AppliedSearch.fromQuery("dup"), "character", "Other") as LibraryResult.Failed
        assertEquals(LibraryResult.Failed.Code.Conflict, again.code)
        assertEquals(first.id, again.matchId)
        assertEquals(first.id, t.library.matchSavedSearch(AppliedSearch.fromQuery("dup"))?.id)
        assertNull(t.library.matchSavedSearch(AppliedSearch.fromQuery("nope")))
        val sorted = AppliedSearch.fromQuery("dup").copy(sort = "Oldest")
        assertNotNull(ok(t.library.createSavedSearch(sorted, "search", null)))
    }

    @Test
    fun typeFilterAndNameFilter() = runBlocking {
        t.now = 1_000
        ok(t.library.createSavedSearch(AppliedSearch.fromQuery("one"), "search", "Blue Hair"))
        t.now = 2_000
        ok(t.library.createSavedSearch(AppliedSearch.fromQuery("two"), "artist", "BLUE artist"))
        t.now = 3_000
        ok(t.library.createSavedSearch(AppliedSearch.fromQuery("three"), "character", "Red"))
        assertEquals(listOf("Red", "BLUE artist", "Blue Hair"), ok(t.library.listSavedSearches("", "")).map { it.name })
        assertEquals(listOf("BLUE artist", "Blue Hair"), ok(t.library.listSavedSearches("blue", "")).map { it.name })
        assertEquals(listOf("BLUE artist"), ok(t.library.listSavedSearches(" Blue ", "artist")).map { it.name })
        assertEquals(listOf("Red"), ok(t.library.listSavedSearches("", "character")).map { it.name })
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.listSavedSearches("", "bogus")))
    }

    @Test
    fun renameAndRetype() = runBlocking {
        val s = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("q"), "search", "Old"))
        t.now = 5_000
        val renamed = ok(t.library.updateSavedSearch(s.id, "  New  ", null))
        assertEquals("New", renamed.name)
        assertEquals("search", renamed.type)
        assertEquals(5_000L, renamed.updatedAt)
        val retyped = ok(t.library.updateSavedSearch(s.id, null, "Character"))
        assertEquals("New", retyped.name)
        assertEquals("character", retyped.type)
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.updateSavedSearch(s.id, null, null)))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.updateSavedSearch(s.id, "  ", null)))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.updateSavedSearch("missing", "x", null)))
        assertEquals("New", ok(t.library.getSavedSearch(s.id)).name)
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.getSavedSearch("missing")))
    }

    @Test
    fun unknownTypeIsBadRequest() = runBlocking {
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.createSavedSearch(AppliedSearch.fromQuery("q"), "album", null)))
        val s = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("q"), "search", null))
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.updateSavedSearch(s.id, null, "album")))
    }

    @Test
    fun storedListsRoundTripAsQtWritesThem() = runBlocking {
        val applied = AppliedSearch("tag", listOf("General", "Explicit"), listOf("Videos"), "Highest score", "2020-01-02", "2021-03-04")
        val s = ok(t.library.createSavedSearch(applied, "search", "Mixed"))
        assertEquals("""["General","Explicit"]""", t.text("select rating from saved_searches where id = ?", s.id))
        assertEquals("""["Videos"]""", t.text("select media from saved_searches where id = ?", s.id))
        assertEquals(applied, s.applied)
        assertEquals(s.id, t.library.matchSavedSearch(applied)?.id)
        // A row exactly as Qt wrote it reads back and matches.
        t.db.write { c ->
            c.exec(
                "insert into saved_searches (id, name, type, query, rating, media, sort, posted_from, posted_to, cover_saved, created_at, updated_at) " +
                    "values ('qt1', 'Qt', 'artist', 'q', '[\"General\",\"Sensitive\",\"Questionable\",\"Explicit\"]', " +
                    "'[\"Images\",\"Animated images\",\"Videos\"]', 'Newest', '', '', 0, 1, 1)",
            )
        }
        val qt = ok(t.library.getSavedSearch("qt1"))
        assertEquals(AppliedSearch.fromQuery("q"), qt.applied)
        assertEquals("qt1", t.library.matchSavedSearch(AppliedSearch.fromQuery("q"))?.id)
    }

    @Test
    fun deleteAndCover() = runBlocking {
        val s = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("c"), "search", null))
        t.now = 9_000
        val c = ok(t.library.setSavedSearchCover(s.id, listOf("101", null, "102", null)))
        assertEquals(true, c.cover.saved)
        assertEquals(listOf("101", null, "102", null), c.cover.faces.map { it?.itemId })
        assertEquals(9_000L, c.updatedAt)
        assertEquals(LibraryResult.Failed.Code.BadRequest, code(t.library.setSavedSearchCover(s.id, listOf(null, null, null, null))))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.setSavedSearchCover("missing", listOf("1", null, null, null))))
        ok(t.library.deleteSavedSearch(s.id))
        assertEquals(LibraryResult.Failed.Code.NotFound, code(t.library.deleteSavedSearch(s.id)))
        assertEquals(0, t.count("select count(*) from saved_searches"))
    }

    @Test
    fun deleteSweepsPreviewsAfterTheDeleteCommitted() = runBlocking {
        val s = ok(t.library.createSavedSearch(AppliedSearch.fromQuery("c"), "search", null))
        ok(t.library.setSavedSearchCover(s.id, listOf("101", null, null, null)))
        val preview = File(t.paths.coverPreviews.apply { mkdirs() }, "101.webp").apply { writeText("p") }
        // The sweep runs on the writer thread; the reader sees only committed rows.
        var rowsSeenBySweep = -1L
        t.paths.afterReferencedQuery = {
            rowsSeenBySweep = runBlocking { t.db.read { c -> c.query("select count(*) from saved_searches") { it.getLong(0) }.first() } }
        }
        ok(t.library.deleteSavedSearch(s.id))
        t.paths.afterReferencedQuery = {}
        assertEquals(0L, rowsSeenBySweep)
        assertEquals(false, preview.exists())
    }
}
