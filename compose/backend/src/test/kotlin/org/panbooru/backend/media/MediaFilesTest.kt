package org.panbooru.backend.media

import kotlinx.coroutines.runBlocking
import okhttp3.Dns
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.backend.net.DestinationOptions
import org.panbooru.backend.net.SafeClient
import org.panbooru.backend.source.GelbooruClient
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.MemorySecrets
import java.io.IOException

class MediaFilesTest {
    @get:Rule val tmp = TemporaryFolder()
    private val server = MockWebServer()
    private lateinit var files: MediaFiles
    private lateinit var client: GelbooruClient

    @Before fun start() {
        server.start()
        val safe = SafeClient(DestinationOptions(), Dns.SYSTEM, testOrigin = server.url("/"))
        client = GelbooruClient(safe, MemorySecrets(), server.url("/index.php").toString())
        files = MediaFiles(client, safe, DerivativeCache(tmp.root))
    }

    @After fun stop() = server.shutdown()

    @Test
    fun originalIsFetchedOnceThenCached() = runBlocking {
        val file = server.url("/images/0a/1b/clip.mp4")
        server.enqueue(MockResponse().setBody("""{"post":[{"id":5,"file_url":"$file","width":10,"height":10}]}"""))
        client.search("", 0)
        server.takeRequest()
        server.enqueue(MockResponse().setBody("VIDEO"))
        val first = files.get(MediaKey("5", MediaKey.Variant.File))
        assertEquals("clip.mp4".substringAfter('.'), first.extension)
        assertArrayEquals("VIDEO".toByteArray(), first.readBytes())
        val again = files.get(MediaKey("5", MediaKey.Variant.File))
        assertEquals(first, again)
        assertEquals(2, server.requestCount) // search + one media fetch
    }

    @Test(expected = IOException::class)
    fun unknownPostFails(): Unit = runBlocking {
        files.get(MediaKey("404", MediaKey.Variant.File))
    }

    @Test
    fun httpErrorIsAnIOException() = runBlocking {
        val file = server.url("/images/0a/1b/x.mp4")
        server.enqueue(MockResponse().setBody("""{"post":[{"id":6,"file_url":"$file"}]}"""))
        client.search("", 0)
        server.enqueue(MockResponse().setResponseCode(404))
        val e = runCatching { files.get(MediaKey("6", MediaKey.Variant.File)) }.exceptionOrNull()
        assertTrue(e.toString(), e is IOException && "404" in e.message!! && "127.0.0.1" !in e.message!!)
    }
}
