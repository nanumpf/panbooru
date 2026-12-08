package org.panbooru.backend.source

import kotlinx.coroutines.runBlocking
import okhttp3.Dns
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import okhttp3.mockwebserver.RecordedRequest
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.panbooru.backend.SecretKeys
import org.panbooru.backend.Secrets
import org.panbooru.backend.net.DestinationOptions
import org.panbooru.backend.net.SafeClient

class MemorySecrets : Secrets {
    val values = mutableMapOf<String, String>()
    var unreadable = false
    override fun get(key: String): String? = if (unreadable) null else values[key] ?: ""
    override fun set(key: String, value: String): Boolean { values[key] = value; return true }
    override fun remove(key: String) { values.remove(key) }
}

class GelbooruClientTest {
    private val server = MockWebServer()
    private val secrets = MemorySecrets()
    private lateinit var client: GelbooruClient

    @Before fun start() {
        server.start()
        val safe = SafeClient(DestinationOptions(), Dns.SYSTEM, testOrigin = server.url("/"))
        client = GelbooruClient(safe, secrets, apiBase = server.url("/index.php").toString())
    }

    @After fun stop() = server.shutdown()

    private fun ok(body: String) = MockResponse().setBody(body).setHeader("Content-Type", "application/json")

    private fun saveCreds() {
        secrets.set(SecretKeys.USER_ID, "12345")
        secrets.set(SecretKeys.API_KEY, "KEYabcdef123456")
    }

    private fun RecordedRequest.param(name: String) = requestUrl!!.queryParameterValues(name)

    @Test
    fun searchSendsLimitAndPid() = runBlocking {
        server.enqueue(ok(fixture("posts.json")))
        val r = client.search("video -rating:explicit", 2)
        assertTrue(r.toString(), r is SourceResult.Ok)
        val page = (r as SourceResult.Ok).value
        assertEquals(2, page.posts.size)
        assertEquals(14684182L, page.total)
        val req = server.takeRequest()
        assertEquals(listOf("dapi"), req.param("page"))
        assertEquals(listOf("1"), req.param("json"))
        assertEquals(listOf("post"), req.param("s"))
        assertEquals(listOf("index"), req.param("q"))
        assertEquals(listOf("20"), req.param("limit"))
        assertEquals(listOf("2"), req.param("pid"))
        assertEquals(listOf("video -rating:explicit"), req.param("tags"))
        assertNull(req.getHeader("Cookie"))
        assertNull(req.getHeader("Origin"))
    }

    @Test
    fun credentialsAppendedOnce() = runBlocking {
        saveCreds()
        server.enqueue(ok(fixture("posts.json")))
        client.search("a", 0)
        val req = server.takeRequest()
        assertEquals(listOf("12345"), req.param("user_id"))
        assertEquals(listOf("KEYabcdef123456"), req.param("api_key"))
    }

    @Test
    fun anonymousWhenNothingConfigured() = runBlocking {
        server.enqueue(ok(fixture("posts.json")))
        assertTrue(client.search("a", 0) is SourceResult.Ok)
        val req = server.takeRequest()
        assertTrue(req.param("api_key").isEmpty())
        assertTrue(req.param("user_id").isEmpty())
    }

    @Test
    fun partialCredentialsSendNothing() = runBlocking {
        secrets.set(SecretKeys.USER_ID, "12345")
        val r = client.search("a", 0)
        assertEquals(SourceResult.Reason.Credentials, (r as SourceResult.Failure).reason)
        assertEquals(0, server.requestCount)
    }

    @Test
    fun unreadableSecretsSendNothing() = runBlocking {
        saveCreds()
        secrets.unreadable = true
        val r = client.search("a", 0)
        assertEquals(SourceResult.Reason.Credentials, (r as SourceResult.Failure).reason)
        assertEquals(0, server.requestCount)
    }

    @Test
    fun rateLimitedIsReportedNotRetried() = runBlocking {
        server.enqueue(MockResponse().setResponseCode(429).setHeader("Retry-After", "20"))
        server.enqueue(ok(fixture("posts.json")))
        val r = client.search("a", 0)
        val f = r as SourceResult.Failure
        assertEquals(SourceResult.Reason.RateLimited, f.reason)
        assertEquals("Gelbooru is rate limiting requests. Try again shortly.", f.message)
        assertEquals(1, server.requestCount)
    }

    @Test
    fun emptyHtmlAndAuthErrors() = runBlocking {
        server.enqueue(ok(fixture("empty.json")))
        val empty = (client.search("zzz", 0) as SourceResult.Ok).value
        assertTrue(empty.posts.isEmpty())
        assertNull(empty.total)
        server.enqueue(MockResponse().setBody("<html>nope</html>").setHeader("Content-Type", "text/html"))
        assertEquals(SourceResult.Reason.Invalid, (client.search("a", 0) as SourceResult.Failure).reason)
        server.enqueue(MockResponse().setResponseCode(401).setBody("{}"))
        assertEquals(SourceResult.Reason.Auth, (client.search("a", 0) as SourceResult.Failure).reason)
    }

    @Test
    fun autocompleteQuery() = runBlocking {
        server.enqueue(ok(fixture("autocomplete.json")))
        val tags = (client.autocomplete("ha_t%") as SourceResult.Ok).value
        assertEquals(3, tags.size)
        val req = server.takeRequest()
        assertEquals(listOf("tag"), req.param("s"))
        assertEquals(listOf("ha\\_t\\%%"), req.param("name_pattern"))
        assertEquals(listOf("count"), req.param("orderby"))
        assertEquals(listOf("10"), req.param("limit"))
    }

    @Test
    fun mediaUrlsStayInTheClient() = runBlocking {
        server.enqueue(ok(fixture("posts.json")))
        val posts = (client.search("a", 0) as SourceResult.Ok).value.posts
        val video = posts[0]
        assertTrue(client.mediaUrl(MediaKey(video.id, MediaKey.Variant.File))!!.endsWith(".mp4"))
        assertTrue(client.mediaUrl(MediaKey(video.id, MediaKey.Variant.Preview))!!.endsWith(".jpg"))
        // No distinct sample: the sample key falls back to the file.
        assertEquals(client.mediaUrl(MediaKey(video.id, MediaKey.Variant.File)), client.mediaUrl(MediaKey(video.id, MediaKey.Variant.Sample)))
        assertNull(client.mediaUrl(MediaKey("nope", MediaKey.Variant.File)))
        assertFalse(video.toString().contains("gelbooru.com"))
    }

    @Test
    fun metadataForCarriesThePostAndItsRememberedUrls() = runBlocking {
        server.enqueue(ok(fixture("posts.json")))
        val video = (client.search("a", 0) as SourceResult.Ok).value.posts[0]
        val m = client.metadataFor(video)!!
        assertEquals(video.id, m.remoteId)
        assertEquals(video.tags, m.tags)
        assertEquals(video.width.toDouble(), m.width, 0.0)
        assertEquals(video.rating.trim(), m.rating)
        assertEquals(video.score?.toDouble(), m.score)
        assertEquals(video.postedAtMs?.toDouble(), m.postedAt)
        assertEquals(client.mediaUrl(MediaKey(video.id, MediaKey.Variant.File)), m.fileUrl)
        assertEquals(client.mediaUrl(MediaKey(video.id, MediaKey.Variant.Preview)), m.previewUrl)
        assertNull(m.fileSize)
        assertNull(client.metadataFor(video.copy(id = "nope")))
    }

    @Test
    fun validateProbesAndStores() = runBlocking {
        server.enqueue(MockResponse().setResponseCode(401).setBody("{}"))
        val bad = client.validate("12345", "KEYabcdef123456") as SourceResult.Failure
        assertEquals(SourceResult.Reason.Auth, bad.reason)
        assertTrue(secrets.values.isEmpty())
        server.takeRequest()

        server.enqueue(ok(fixture("posts.json")))
        assertTrue(client.validate(" 12345 ", "KEYabcdef123456") is SourceResult.Ok)
        val req = server.takeRequest()
        assertEquals(listOf("1"), req.param("limit"))
        assertEquals(listOf("12345"), req.param("user_id"))
        assertEquals("12345", secrets.values[SecretKeys.USER_ID])
        assertEquals("KEYabcdef123456", secrets.values[SecretKeys.API_KEY])
        assertEquals("1", secrets.values[SecretKeys.VALIDATED])
    }

    @Test
    fun validateRejectsSuccessFalseAndKeepsStoredPair() = runBlocking {
        saveCreds()
        server.enqueue(ok("""{"success":false}"""))
        val r = client.validate("77", "OTHERKEY1234") as SourceResult.Failure
        assertEquals(SourceResult.Reason.Auth, r.reason)
        assertEquals("12345", secrets.values[SecretKeys.USER_ID])
        assertEquals("KEYabcdef123456", secrets.values[SecretKeys.API_KEY])
        val blank = client.validate("", "x") as SourceResult.Failure
        assertEquals(SourceResult.Reason.Credentials, blank.reason)
        assertEquals(1, server.requestCount)
    }
    @Test
    fun lookupTagsAsksForNamesInChunksOf100() = runBlocking {
        saveCreds()
        assertTrue(client.hasCredentials())
        val names = (0 until 150).map { "t$it" }
        server.enqueue(ok("""{"tag":[{"name":"t0","type":1,"count":3}]}"""))
        server.enqueue(ok("""{"tag":[{"name":"t149","type":4,"count":2}]}"""))
        val r = client.lookupTags(names + "t0" + "")
        assertEquals(listOf(Tag("t0", "artist", 3), Tag("t149", "character", 2)), (r as SourceResult.Ok).value)
        val first = server.takeRequest()
        assertEquals(listOf("tag"), first.param("s"))
        assertEquals(listOf("index"), first.param("q"))
        assertEquals(listOf(names.take(100).joinToString(" ")), first.param("names"))
        assertEquals(listOf(names.drop(100).joinToString(" ")), server.takeRequest().param("names"))
        assertTrue((client.lookupTags(emptyList()) as SourceResult.Ok).value.isEmpty())
        assertEquals(2, server.requestCount)
    }

    @Test
    fun lookupTagsFailsWhenNothingCameBack() = runBlocking {
        assertFalse(client.hasCredentials())
        server.enqueue(MockResponse().setResponseCode(404))
        val r = client.lookupTags(listOf("a"))
        assertEquals(SourceResult.Reason.Invalid, (r as SourceResult.Failure).reason)
    }
}
