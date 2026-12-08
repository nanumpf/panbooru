package org.panbooru.backend.library

import kotlinx.coroutines.runBlocking
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.double
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.core.library.PostMetadata
import org.panbooru.core.library.splitQuery
import org.panbooru.core.library.unsupportedExplanation
import org.panbooru.store.exec
import java.io.File

/** The searches, suggestions and orders of tests/vectors/library.json, run against a real database. */
class SearchVectorsTest {
    @get:Rule
    val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb
    private lateinit var lib: JsonObject

    @Before
    fun setUp() {
        t = folder.libraryDb()
        val dir = System.getProperty("vectorsDir") ?: error("vectorsDir not set")
        lib = Json.parseToJsonElement(File(dir, "library.json").readText()).jsonObject
        runBlocking { buildCorpus() }
    }

    @After
    fun tearDown() = t.close()

    private fun JsonObject.text(key: String) = (this[key] as? JsonPrimitive)?.takeIf { it !is JsonNull }?.content
    private fun JsonObject.number(key: String) = (this[key] as? JsonPrimitive)?.takeIf { it !is JsonNull }?.double

    /** Rebuilds the corpus the exporter used, with its fixed item ids (as tst_libraryvectors.cpp does). */
    private suspend fun buildCorpus() {
        lib["corpus"]!!.jsonArray.map { it.jsonObject }.forEachIndexed { n, c ->
            val id = c.text("id")!!
            t.now = 5000L + n * 10
            val saved = (t.library.addFavorite(
                SaveSource.Remote(
                    PostMetadata(
                        remoteId = c.text("remoteId")!!,
                        tags = c["tags"]!!.jsonArray.map { it.jsonPrimitive.content },
                        width = c.number("width") ?: 0.0,
                        height = c.number("height") ?: 0.0,
                        fileUrl = "https://img4.gelbooru.com/images/aa/bb/" + c.text("file"),
                        rating = c.text("rating") ?: "",
                        score = c.number("score"),
                        fileSize = c.number("fileSize"),
                        postedAt = c.number("postedAt"),
                    ),
                ),
            ) as LibraryResult.Ok).value
            t.db.write { db ->
                db.exec("pragma foreign_keys = off")
                db.exec("update saved_items set id = ? where id = ?", id, saved.itemId)
                db.exec("update post_snapshots set item_id = ? where item_id = ?", id, saved.itemId)
                db.exec("update favorites set item_id = ? where item_id = ?", id, saved.itemId)
                db.exec("update jobs set item_id = ?, dedup_key = ? where item_id = ?", id, "original:$id", saved.itemId)
                db.exec("pragma foreign_keys = on")
                val state = c.text("mediaState")
                if (!state.isNullOrEmpty()) {
                    db.exec(
                        "insert into media_objects (id, content_hash, relative_path, mime, byte_size, verified_at, state) " +
                            "values (?, ?, ?, 'image/png', 1, 1, ?)",
                        "m-$id", "h-$id", "media/originals/$id", state,
                    )
                    db.exec("update saved_items set media_id = ? where id = ?", "m-$id", id)
                }
                c.text("jobError")?.let { db.exec("update jobs set state = 'failed', error = ? where item_id = ?", it, id) }
            }
        }
        t.db.write { db ->
            for ((name, category) in lib["categories"]!!.jsonObject) {
                db.exec(
                    "insert or ignore into source_tags (source, name, category, fetched_at, count) values ('gelbooru', ?, ?, 1, 0)",
                    name, category.jsonPrimitive.content,
                )
            }
            db.exec("insert into albums (id, name, created_at, updated_at) values ('album-1', 'One', 1, 1), ('album-2', 'Two', 2, 2)")
            for ((item, at) in listOf("item-c" to 100, "item-a" to 200, "item-e" to 300, "item-g" to 400)) {
                db.exec("insert into album_items (album_id, item_id, added_at) values ('album-1', ?, ?)", item, at)
            }
        }
    }

    /** The cases the Qt test skips: native query syntax (OR groups, wildcards, meta keys) diverges from the legacy vectors. */
    private fun usesNativeSyntax(query: String): Boolean {
        if (query.any { it == '{' || it == '}' || it == '~' || it == '*' }) return true
        return splitQuery(query).any { token ->
            val name = token.removePrefix("-")
            val colon = name.indexOf(':')
            colon > 0 && name.substring(0, colon).lowercase() in setOf("rating", "score", "width", "height", "id", "md5")
        }
    }

    private fun scopeOf(c: JsonObject) =
        if (c.text("scope") == "album") SearchSpec.Scope.Album else SearchSpec.Scope.Favorites

    private fun strings(v: kotlinx.serialization.json.JsonElement?) = (v as? JsonArray).orEmpty().map { it.jsonPrimitive.content }

    private fun expectedPost(p: JsonObject) = LibraryPost(
        id = p.text("id")!!,
        remoteId = p.text("remoteId")!!,
        rating = p.text("rating"),
        score = p.number("score"),
        fileSize = p.number("fileSize"),
        postedAt = p.number("postedAt"),
        addedAt = p.number("addedAt")!!.toLong(),
        tags = p["tagList"]!!.jsonArray.map { TagRef(it.jsonObject.text("name")!!, it.jsonObject.text("category")!!) },
        width = p.number("width")!!.toInt(),
        height = p.number("height")!!.toInt(),
        availability = Availability.valueOf(p.text("availability")!!.replaceFirstChar { it.uppercase() }),
        isVideo = p.text("kind") == "video",
        mediaType = p.text("mediaType")!!,
    )

    @Test
    fun searches() = runBlocking {
        val cases = lib["searches"]!!.jsonArray.map { it.jsonObject }
        assertEquals(722, cases.size)
        val run = cases.filterNot { usesNativeSyntax(it.text("query")!!) }
        assertEquals(60, cases.size - run.size)
        assertEquals(662, run.size)
        for (c in run) {
            val spec = SearchSpec(
                scope = scopeOf(c),
                albumId = c.text("albumId"),
                query = c.text("query")!!,
                ratings = strings(c["ratings"]),
                sort = c.text("sort")!!,
            )
            val (result, posts) = t.db.read { db -> db.searchItems(spec).let { it to db.presentItems(it.rows) } }
            val what = "${c.text("scope")} sort=${spec.sort} q='${spec.query}' ratings=${spec.ratings}"
            assertEquals(what, c["posts"]!!.jsonArray.map { expectedPost(it.jsonObject) }, posts)
            assertEquals(what, posts.size, result.total)
            val legacy = c.text("explanation").orEmpty()
            assertEquals(what, if (legacy.isEmpty()) "" else unsupportedExplanation(), result.explanation)
        }
    }

    @Test
    fun suggestions() = runBlocking {
        val cases = lib["suggestions"]!!.jsonArray.map { it.jsonObject }
        assertEquals(22, cases.size)
        for (c in cases) {
            val actual = t.db.read { db -> db.suggestTags(scopeOf(c), c.text("albumId"), c.text("pattern")!!) }
            val expected = c["suggestions"]!!.jsonArray.map { it.jsonObject.text("name")!! to it.jsonObject.number("count")!!.toInt() }
            assertEquals("pattern '${c.text("pattern")}'", expected, actual.map { it.name to it.count })
        }
    }

    @Test
    fun orders() = runBlocking {
        val cases = lib["orders"]!!.jsonArray.map { it.jsonObject }
        assertEquals(50, cases.size)
        for (c in cases) {
            val scope = scopeOf(c)
            val spec = SearchSpec(
                scope = scope,
                albumId = if (scope == SearchSpec.Scope.Album) "album-1" else null,
                sort = c.text("sort")!!,
                seed = c.number("seed")!!.toLong(),
            )
            val ids = t.db.read { db -> db.searchItems(spec).rows.map { it.id } }
            assertEquals("${c.text("scope")} ${spec.sort} seed ${spec.seed}", strings(c["ids"]), ids)
        }
    }

    @Test
    fun favoritesPageAndSuggestions() = runBlocking {
        val page = t.library.favoritesPage("solo", "Oldest")
        assertEquals("Oldest", page.sort)
        assertEquals(true, page.searched)
        assertEquals(page.posts.map { it.remoteId.toInt() }.sorted(), page.posts.map { it.remoteId.toInt() })
        assertEquals(true, page.posts.isNotEmpty())
        assertEquals("Date added", t.library.favoritesPage("", "nonsense").sort)
        assertEquals(false, t.library.favoritesPage("", "Newest").searched)
        assertEquals(8, t.db.read { it.countItems(SearchSpec.Scope.Favorites) })
        assertEquals(4, t.db.read { it.countItems(SearchSpec.Scope.Album, "album-1") })
        assertEquals("solo", t.library.favoriteSuggestions("SO").first().name)
    }
}
