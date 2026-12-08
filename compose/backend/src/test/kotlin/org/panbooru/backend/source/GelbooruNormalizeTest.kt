package org.panbooru.backend.source

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonElement
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

fun fixture(name: String): String =
    GelbooruNormalizeTest::class.java.getResource("/gelbooru/$name")!!.readText()

private fun json(text: String): JsonElement = Json.parseToJsonElement(text)

/** Ports the normalisation parts of tests/tst_source.cpp. */
class GelbooruNormalizeTest {
    @Test
    fun postsFixtureNormalizes() {
        val posts = normalizePosts(json(fixture("posts.json")))
        assertEquals(2, posts.size)
        val video = posts[0].post
        assertEquals("15358368", video.id)
        assertEquals(MediaType.Video, video.mediaType)
        assertEquals("general", video.rating)
        assertEquals(1, video.score)
        assertEquals(854, video.width)
        assertEquals(480, video.height)
        assertEquals(1795860066000L, video.postedAtMs) // 04:01:06 -0600
        assertTrue("video" in video.tags)
        // The video's sample equals its file, so there is no distinct sample.
        assertNull(posts[0].urls.sample)
        assertTrue(posts[0].urls.preview!!.endsWith(".jpg"))
        val image = posts[1]
        assertTrue(image.urls.sample!!.endsWith(".jpg"))
        assertEquals(MediaType.Image, image.post.mediaType)
        assertTrue("c++" in image.post.tags)
    }

    @Test
    fun totalCountReadsAttributes() {
        assertEquals(14684182L, totalCount(json(fixture("posts.json"))))
        assertNull(totalCount(json(fixture("empty.json"))))
        assertTrue(normalizePosts(json(fixture("empty.json"))).isEmpty())
    }

    @Test
    fun singlePostObjectAndMissingFields() {
        val posts = normalizePosts(json("""{"post":{"id":"7","file_url":"https://img3.gelbooru.com/images/a/b/x.gif"}}"""))
        assertEquals(1, posts.size)
        val p = posts[0]
        assertEquals(0, p.post.width)
        assertNull(p.post.score)
        assertNull(p.post.postedAtMs)
        assertEquals(MediaType.Animated, p.post.mediaType)
        assertEquals(p.urls.file, p.urls.preview) // preview falls back to the file
    }

    @Test
    fun postedAtFormats() {
        assertEquals(1795860066000L, postedAtMs("Sat Nov 28 04:01:06 -0600 2026"))
        assertEquals(1795860066000L, postedAtMs("Nov 28 04:01:06 -0600 2026"))
        assertEquals(0L, postedAtMs("1970-01-01T00:00:00Z"))
        assertEquals(1500L, postedAtMs("1970-01-01T00:00:01.500Z"))
        assertNull(postedAtMs(""))
        assertNull(postedAtMs("yesterday"))
        assertNull(postedAtMs("Sat Foo 28 04:01:06 -0600 2026"))
    }

    @Test
    fun tagsNormalize() {
        val tags = normalizeTags(json(fixture("autocomplete.json")))
        assertEquals(3, tags.size)
        assertEquals(Tag("hat", "general", 1737201), tags[0])
        assertEquals("character", tags[1].category)
        assertEquals("unknown", tags[2].category)
    }

    @Test
    fun tagPrefixEscapes() {
        assertEquals("ha\\_t\\%%", tagPrefix("ha_t%"))
        assertEquals("a\\\\b%", tagPrefix("a\\b"))
        assertEquals("", tagPrefix(""))
    }

    @Test
    fun ratingTagsCompile() {
        assertEquals("-rating:explicit -rating:questionable", compileRatingTags(listOf("sensitive", "general")))
        assertEquals("rating:explicit", compileRatingTags(listOf("explicit")))
        assertEquals("", compileRatingTags(emptyList()))
        assertEquals("", compileRatingTags(listOf("general", "sensitive", "questionable", "explicit")))
    }

    @Test
    fun entitiesDecode() {
        assertEquals("girls'_frontline", decodeEntities("girls&#039;_frontline"))
        assertEquals("a&b \"c\" <d> 'e", decodeEntities("a&amp;b &quot;c&quot; &lt;d&gt; &#x27;e"))
        assertEquals("plain_tag", decodeEntities("plain_tag"))
        assertEquals("&bogus; &#0; &#xD800;", decodeEntities("&bogus; &#0; &#xD800;"))
        assertEquals("😀", decodeEntities("&#x1F600;"))
    }

    @Test
    fun tagEntitiesDecoded() {
        val posts = normalizePosts(json("""{"post":[{"id":1,"tags":"girls&#039;_frontline a&amp;b","file_url":"https://img3.gelbooru.com/images/aa/bb/x.png"}]}"""))
        assertEquals(listOf("girls'_frontline", "a&b"), posts[0].post.tags)
    }

    @Test
    fun videoDetectionIgnoresQuery() {
        assertTrue(isVideoUrl("https://img3.gelbooru.com/images/a/b/x.WEBM"))
        assertFalse(isVideoUrl("https://img3.gelbooru.com/images/a/b/x.png?v=.mp4"))
    }
}
