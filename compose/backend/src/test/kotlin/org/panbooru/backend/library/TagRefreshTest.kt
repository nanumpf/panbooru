package org.panbooru.backend.library

import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag
import org.panbooru.store.exec
import org.panbooru.store.query

private class TagSource : Source {
    var credentials = true
    var fail = false
    val lookups = mutableListOf<List<String>>()

    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> = error("unused")
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> = error("unused")
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> = error("unused")
    override fun hasCredentials() = credentials

    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> {
        lookups += names
        if (fail) return SourceResult.Failure(SourceResult.Reason.Unavailable, "Gelbooru could not be reached")
        return SourceResult.Ok(names.map { Tag(it, "artist", 7) })
    }
}

class TagRefreshTest {
    @get:Rule val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb
    private val source = TagSource()
    private val day = 24L * 60 * 60 * 1000

    @Before fun setUp() = runBlocking {
        t = folder.libraryDb()
        t.library.addFavorite(SaveSource.Remote(testPost("1", tags = listOf("fresh", "stale", "new"))))
        t.now = 10 * day
        t.db.write { c ->
            c.exec("insert into source_tags (source, name, category, count, fetched_at) values ('gelbooru', 'fresh', 'general', 1, ?)", t.now - day + 1000)
            c.exec("insert into source_tags (source, name, category, count, fetched_at) values ('gelbooru', 'stale', 'character', 2, ?)", t.now - day - 1)
        }
    }

    @After fun tearDown() = t.close()

    private suspend fun stored(): Map<String, Pair<String, Long>> = t.db.read { c ->
        c.query("select name, category, fetched_at from source_tags") { it.getText(0) to (it.getText(1) to it.getLong(2)) }.toMap()
    }

    @Test
    fun onlyStaleNamesAreRequested() = runBlocking {
        refreshSavedTags(t.library, source)!!.join()
        assertEquals(listOf(listOf("new", "stale")), source.lookups)
        val tags = stored()
        assertEquals("general" to (t.now - day + 1000), tags["fresh"])
        assertEquals("artist" to t.now, tags["stale"])
        assertEquals("artist" to t.now, tags["new"])
    }

    @Test
    fun failuresKeepTheOldCategories() = runBlocking {
        source.fail = true
        val before = stored()
        refreshSavedTags(t.library, source)!!.join()
        assertEquals(1, source.lookups.size)
        assertEquals(before, stored())
    }

    @Test
    fun skippedWithoutCredentials() = runBlocking {
        source.credentials = false
        refreshSavedTags(t.library, source)?.join()
        assertEquals(emptyList<List<String>>(), source.lookups)
    }

    @Test
    fun onePassAtATime() = runBlocking {
        val first = refreshSavedTags(t.library, source)
        assertNull(refreshSavedTags(t.library, source))
        first!!.join()
        assertEquals(1, source.lookups.size)
    }
}
