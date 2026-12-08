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
}
