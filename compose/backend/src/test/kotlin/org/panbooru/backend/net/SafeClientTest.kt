package org.panbooru.backend.net

import kotlinx.coroutines.runBlocking
import okhttp3.Dns
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.net.InetAddress

class SafeClientTest {
    private val server = MockWebServer()

    @Before fun start() = server.start()
    @After fun stop() = server.shutdown()

    /** A client that treats the mock server as gelbooru.com for the policy. */
    private fun testClient() = SafeClient(DestinationOptions(), Dns.SYSTEM, testOrigin = server.url("/"))

    private fun apiUrl() = server.url("/index.php?page=dapi&json=1").toString()

    @Test
    fun okReturnsBody() = runBlocking {
        server.enqueue(MockResponse().setBody("{}").setHeader("Content-Type", "application/json"))
        val r = testClient().get(apiUrl(), FetchKind.Api)
        assertTrue(r.toString(), r is FetchResult.Ok && String(r.bytes) == "{}")
    }

    @Test
    fun redirectIsRefused() = runBlocking {
        server.enqueue(MockResponse().setResponseCode(302).setHeader("Location", server.url("/index.php?x=1")))
        val r = testClient().get(apiUrl(), FetchKind.Api)
        assertEquals(FetchResult.Rejected("redirect"), r)
        assertEquals(1, server.requestCount)
    }

    @Test
    fun blockedDnsAnswerRefused() = runBlocking {
        val loopback = object : Dns {
            override fun lookup(hostname: String) = listOf(InetAddress.getByName("127.0.0.1"))
        }
        val r = SafeClient(DestinationOptions(), loopback).get("https://gelbooru.com/index.php?json=1", FetchKind.Api)
        assertEquals(FetchResult.Rejected("address"), r)
    }

    @Test
    fun policyRejectsBeforeConnecting() = runBlocking {
        val r = testClient().get(server.url("/other.php").toString(), FetchKind.Api)
        assertEquals(FetchResult.Rejected("path"), r)
        assertEquals(0, server.requestCount)
    }

    @Test
    fun status429IsRateLimited() = runBlocking {
        server.enqueue(MockResponse().setResponseCode(429))
        assertEquals(FetchResult.RateLimited, testClient().get(apiUrl(), FetchKind.Api))
    }

    @Test
    fun status503IsRateLimited() = runBlocking {
        server.enqueue(MockResponse().setResponseCode(503))
        assertEquals(FetchResult.RateLimited, testClient().get(apiUrl(), FetchKind.Api))
    }

    @Test
    fun mediaRequestsCarryTheGelbooruReferer() = runBlocking {
        server.enqueue(MockResponse().setBody("img"))
        testClient().get(server.url("/images/0a/1b/x.jpg").toString(), FetchKind.Media)
        val req = server.takeRequest()
        assertEquals("https://gelbooru.com/", req.getHeader("Referer"))
        assertEquals("Panbooru/0.1", req.getHeader("User-Agent"))
        assertEquals("*/*", req.getHeader("Accept"))
    }

    @Test
    fun apiRequestsSendNoReferer() = runBlocking {
        server.enqueue(MockResponse().setBody("{}"))
        testClient().get(apiUrl(), FetchKind.Api)
        val req = server.takeRequest()
        assertEquals(null, req.getHeader("Referer"))
        assertEquals("Panbooru/0.1", req.getHeader("User-Agent"))
        assertEquals("application/json, */*;q=0.1", req.getHeader("Accept"))
    }

    private var now = 1_000_000L
    private fun clockClient() = SafeClient(DestinationOptions(), Dns.SYSTEM, testOrigin = server.url("/"), clock = { now })

    @Test
    fun oversizedBodyIsRefused() = runBlocking {
        server.enqueue(MockResponse().setBody("x".repeat(2000)))
        assertEquals(FetchResult.Rejected("size"), testClient().get(apiUrl(), FetchKind.Api, maxBytes = 1000))
        server.enqueue(MockResponse().setChunkedBody("x".repeat(2000), 100)) // no Content-Length
        assertEquals(FetchResult.Rejected("size"), testClient().get(apiUrl(), FetchKind.Api, maxBytes = 1000))
    }

    @Test
    fun downloadStreamsToFileWithinTheCap() = runBlocking {
        val dest = java.io.File.createTempFile("download", ".bin")
        server.enqueue(MockResponse().setBody("VIDEO-BYTES"))
        val url = server.url("/images/0a/1b/v.mp4").toString()
        assertTrue(testClient().download(url, FetchKind.Media, dest) is FetchResult.Ok)
        assertEquals("VIDEO-BYTES", dest.readText())
        server.enqueue(MockResponse().setChunkedBody("y".repeat(5000), 512))
        assertEquals(FetchResult.Rejected("size"), testClient().download(url, FetchKind.Media, dest, maxBytes = 1000))
        assertTrue("a refused download leaves no partial file", !dest.exists())
    }

    @Test
    fun rateLimitBlocksFurtherRequestsUntilTheWaitPassed() = runBlocking {
        val client = clockClient()
        server.enqueue(MockResponse().setResponseCode(429))
        assertEquals(FetchResult.RateLimited, client.get(apiUrl(), FetchKind.Api))
        // Within the 2 s backoff: refused without a request; media has its own state.
        assertEquals(FetchResult.RateLimited, client.get(apiUrl(), FetchKind.Api))
        assertEquals(1, server.requestCount)
        now += 2_001
        server.enqueue(MockResponse().setBody("{}"))
        assertTrue(client.get(apiUrl(), FetchKind.Api) is FetchResult.Ok)
        // Success resets: the next 429 waits the base 2 s again, not 4 s.
        server.enqueue(MockResponse().setResponseCode(503))
        client.get(apiUrl(), FetchKind.Api)
        now += 2_001
        server.enqueue(MockResponse().setBody("{}"))
        assertTrue(client.get(apiUrl(), FetchKind.Api) is FetchResult.Ok)
    }

    @Test
    fun consecutiveFailuresBackOffExponentially() = runBlocking {
        val client = clockClient()
        server.enqueue(MockResponse().setResponseCode(429))
        client.get(apiUrl(), FetchKind.Api)
        now += 2_001
        server.enqueue(MockResponse().setResponseCode(429))
        client.get(apiUrl(), FetchKind.Api) // second failure: 4 s
        now += 3_000
        assertEquals(FetchResult.RateLimited, client.get(apiUrl(), FetchKind.Api))
        assertEquals(2, server.requestCount)
        now += 1_001
        server.enqueue(MockResponse().setBody("{}"))
        assertTrue(client.get(apiUrl(), FetchKind.Api) is FetchResult.Ok)
    }

    @Test
    fun retryAfterLongerThanBackoffWins() = runBlocking {
        val client = clockClient()
        server.enqueue(MockResponse().setResponseCode(429).setHeader("Retry-After", "20"))
        client.get(apiUrl(), FetchKind.Api)
        now += 10_000
        assertEquals(FetchResult.RateLimited, client.get(apiUrl(), FetchKind.Api))
        now += 10_001
        server.enqueue(MockResponse().setBody("{}"))
        assertTrue(client.get(apiUrl(), FetchKind.Api) is FetchResult.Ok)
        assertEquals(2, server.requestCount)
    }

    @Test
    fun mediaBackoffDoesNotBlockApi() = runBlocking {
        val client = clockClient()
        server.enqueue(MockResponse().setResponseCode(429))
        client.get(server.url("/images/0a/1b/x.jpg").toString(), FetchKind.Media)
        server.enqueue(MockResponse().setBody("{}"))
        assertTrue(client.get(apiUrl(), FetchKind.Api) is FetchResult.Ok)
    }
}
