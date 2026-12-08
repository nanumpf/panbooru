package org.panbooru.backend.library

import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeout
import kotlinx.coroutines.runBlocking
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.core.library.PostMetadata
import org.panbooru.core.library.snapshotJson
import org.panbooru.store.exec
import org.panbooru.store.query
import java.io.File

class ItemStoreTest {
    @get:Rule
    val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb

    @Before
    fun setUp() {
        t = folder.libraryDb()
    }

    @After
    fun tearDown() = t.close()

    private fun ok(r: LibraryResult<SaveResult>) = (r as LibraryResult.Ok).value

    @Test
    fun favoriteWritesQtRows() = runBlocking {
        val m = testPost("100")
        val saved = ok(t.library.addFavorite(SaveSource.Remote(m)))
        assertEquals("favorite", saved.membership)
        assertEquals("queued", saved.original)
        assertEquals(1, t.count("select count(*) from saved_items"))
        assertEquals("1", t.text("select hash_version from saved_items"))
        assertEquals(org.panbooru.core.library.metadataHash(m), t.text("select metadata_hash from saved_items"))
        assertEquals(snapshotJson(m), t.text("select snapshot from post_snapshots"))
        assertEquals(saved.itemId, t.text("select item_id from favorites"))
        assertEquals("1000", t.text("select favorited_at from favorites"))
        assertEquals("0", t.text("select imported from favorites"))
        assertEquals("original:${saved.itemId}", t.text("select dedup_key from jobs"))
        assertEquals("queued", t.text("select state from jobs"))
        assertEquals("original", t.text("select kind from jobs"))
        assertEquals("https://img4.gelbooru.com/images/aa/bb/a.jpg", t.text("select file_url from jobs"))
    }

    @Test
    fun resaveWithQueryStringDedupes() = runBlocking {
        val first = ok(t.library.addFavorite(SaveSource.Remote(testPost("100"))))
        val again = ok(
            t.library.addFavorite(
                SaveSource.Remote(testPost("100").copy(fileUrl = "https://img4.gelbooru.com/images/aa/bb/a.jpg?x=1#y")),
            ),
        )
        assertEquals(first.itemId, again.itemId)
        assertEquals(1, t.count("select count(*) from saved_items"))
        assertEquals(1, t.count("select count(*) from favorites"))
        assertEquals(1, t.count("select count(*) from jobs"))
    }

    @Test
    fun invalidMetadataIsBadRequest() = runBlocking {
        for (bad in listOf(testPost("1").copy(fileUrl = ""), testPost("1").copy(width = Double.NaN), testPost("")) ) {
            val r = t.library.addFavorite(SaveSource.Remote(bad)) as LibraryResult.Failed
            assertEquals(LibraryResult.Failed.Code.BadRequest, r.code)
            assertEquals("Post metadata is invalid", r.message)
        }
        assertEquals(0, t.count("select count(*) from saved_items"))
    }

    @Test
    fun itemSourceReusesStoredSnapshot() = runBlocking {
        val first = ok(t.library.addFavorite(SaveSource.Remote(testPost("5", "e.png"))))
        t.library.removeFavorite(first.itemId)
        assertEquals(0, t.count("select count(*) from favorites"))
        val again = ok(t.library.addFavorite(SaveSource.Item(first.itemId)))
        assertEquals(first.itemId, again.itemId)
        assertEquals(1, t.count("select count(*) from saved_items"))
        assertEquals(1, t.count("select count(*) from favorites"))
        val missing = t.library.addFavorite(SaveSource.Item("nope")) as LibraryResult.Failed
        assertEquals(LibraryResult.Failed.Code.BadRequest, missing.code)
    }

    @Test
    fun favoriteIdsMapsRemoteIds() = runBlocking {
        val a = ok(t.library.addFavorite(SaveSource.Remote(testPost("100"))))
        t.library.addFavorite(SaveSource.Remote(testPost("101", "b.jpg")))
        assertEquals(mapOf("100" to a.itemId), t.library.favoriteIds(listOf("100", "999", "100")).filterKeys { it == "100" || it == "999" })
        assertEquals(setOf("100", "101"), t.library.favoriteIds(listOf("100", "101", "7")).keys)
        assertEquals(emptyMap<String, String>(), t.library.favoriteIds(emptyList()))
    }

    @Test
    fun cachedTagCategoriesDefaultsToUnknown() = runBlocking {
        t.db.write { c -> c.refreshTagCategories("gelbooru", listOf(TagCategory("solo", "general", 3), TagCategory("", "x", 1)), 5) }
        assertEquals(mapOf("solo" to "general", "nope" to "unknown"), t.library.cachedTagCategories(listOf("solo", "nope")))
        assertEquals(listOf("solo"), t.db.read { c -> c.readCachedTags("gelbooru", listOf("solo", "nope")).map { it.name } })
        t.library.addFavorite(SaveSource.Remote(testPost("1", tags = listOf("b", "a"))))
        assertEquals(listOf("a", "b"), t.db.read { c -> c.savedTagNames("gelbooru") })
    }

    @Test
    fun changeFlowEmitsFavoritesAndDelta() = runBlocking {
        val seen = java.util.concurrent.CopyOnWriteArrayList<LibraryChange>()
        val job = launch(start = CoroutineStart.UNDISPATCHED) { t.library.changes.collect { seen.add(it) } }
        suspend fun awaitSeen(n: Int) = withTimeout(5_000) { while (seen.size < n) delay(5) }
        val saved = ok(t.library.addFavorite(SaveSource.Remote(testPost("100"))))
        awaitSeen(1)
        assertEquals(setOf(ChangeKind.Favorites, ChangeKind.Items, ChangeKind.Jobs), seen[0].kinds)
        assertEquals(listOf<LibraryDelta>(LibraryDelta.FavoriteAdded(saved.itemId, "100")), seen[0].deltas)
        t.library.removeFavorite(saved.itemId)
        awaitSeen(2)
        assertEquals(listOf<LibraryDelta>(LibraryDelta.FavoriteRemoved(saved.itemId, "100")), seen[1].deltas)
        job.cancel()
    }

    @Test
    fun albumMembershipAndEnsureSavedItem() = runBlocking {
        t.db.write { c -> c.exec("insert into albums (id, name, created_at, updated_at) values ('al', 'A', 1, 1)") }
        val m = testPost("9", "g.gif")
        val first = t.db.write { c -> ok(c.saveAlbumMembership(m, "al", 50)) }
        assertEquals("album", first.membership)
        assertTrue(first.added)
        assertEquals("50", t.text("select updated_at from albums"))
        val second = t.db.write { c -> ok(c.saveAlbumMembership(m, "al", 60)) }
        assertEquals(false, second.added)
        assertEquals("50", t.text("select updated_at from albums"))
        val missing = t.db.write { c -> c.saveAlbumMembership(m, "zz", 1) } as LibraryResult.Failed
        assertEquals(LibraryResult.Failed.Code.NotFound, missing.code)
        val bare = t.db.write { c -> ok(c.ensureSavedItem(testPost("10", "h.png"), 70)) }
        assertEquals("", bare.membership)
        assertEquals(0, t.count("select count(*) from favorites"))
        assertEquals(2, t.count("select count(*) from jobs"))
    }

    @Test
    fun savedRowsBecomePosts() = runBlocking {
        val m = testPost("100", "v.mp4").copy(postedAt = 7.0, fileSize = 12.0)
        val saved = ok(t.library.addFavorite(SaveSource.Remote(m)))
        t.db.write { c -> c.refreshTagCategories("gelbooru", listOf(TagCategory("solo", "general", 1)), 1) }
        val post = t.db.read { c ->
            c.query(
                "select ${savedItemSelect("favorites.favorited_at")} from saved_items " +
                    "join post_snapshots on post_snapshots.id = saved_items.snapshot_id " +
                    "join favorites on favorites.item_id = saved_items.id $SAVED_ITEM_JOINS",
            ) { savedRowFromQuery(it) }.single().let { row ->
                val cats = c.readCachedTags("gelbooru", listOf("solo", "1girl")).associate { it.name to it.category }
                itemToPost(row) { _, name -> cats[name] ?: "unknown" }
            }
        }
        assertEquals(saved.itemId, post.id)
        assertEquals("100", post.remoteId)
        assertEquals("general", post.rating)
        assertEquals(5.0, post.score)
        assertEquals(12.0, post.fileSize)
        assertEquals(7.0, post.postedAt)
        assertEquals(1000L, post.addedAt)
        assertEquals(listOf(TagRef("1girl", "unknown"), TagRef("solo", "general")), post.tags)
        assertEquals(800, post.width)
        assertEquals(Availability.Queued, post.availability)
        assertTrue(post.isVideo)
        assertEquals("video/mp4", post.mediaType)
        assertEquals("", mediaTypeForPath("/a.jpg"))
    }

    // The enrichment case of tests/vectors/library.json "snapshots" (saved twice through the SQL path).
    @Test
    fun snapshotEnrichmentVectors() = runBlocking {
        val dir = System.getProperty("vectorsDir") ?: error("vectorsDir not set")
        val root = kotlinx.serialization.json.Json.parseToJsonElement(File(dir, "library.json").readText()).jsonObject
        val cases = root["snapshots"]!!.jsonArray.map { it.jsonObject }.filter { it["enrich"]?.jsonPrimitive?.boolean == true }
        assertTrue(cases.isNotEmpty())
        for (case in cases) {
            val a = ok(t.library.addFavorite(SaveSource.Remote(metadataFrom(case["first"]!!.jsonObject))))
            t.now = 2000
            val b = ok(t.library.addFavorite(SaveSource.Remote(metadataFrom(case["second"]!!.jsonObject))))
            assertEquals(case["sameItem"]!!.jsonPrimitive.boolean, a.itemId == b.itemId)
            val snapshot = t.text(
                "select snapshot from post_snapshots join saved_items on saved_items.snapshot_id = post_snapshots.id " +
                    "where saved_items.id = ?",
                a.itemId,
            )
            assertEquals(case["snapshot"]!!.jsonPrimitive.content, snapshot)
        }
    }

    private fun metadataFrom(o: JsonObject): PostMetadata {
        fun text(key: String) = (o[key] as? JsonPrimitive)?.takeIf { it.isString }?.content ?: ""
        fun number(key: String): Double? = (o[key] as? JsonPrimitive)?.takeIf { it !is JsonNull }?.double
        return PostMetadata(
            source = text("source"),
            remoteId = text("remoteId"),
            tags = o["tags"]!!.jsonArray.map { it.jsonPrimitive.content },
            width = number("width") ?: 0.0,
            height = number("height") ?: 0.0,
            fileUrl = text("fileUrl"),
            previewUrl = text("previewUrl"),
            rating = text("rating"),
            score = number("score"),
            fileSize = number("fileSize"),
            postedAt = number("postedAt"),
        )
    }
}
