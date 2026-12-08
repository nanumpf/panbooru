package org.panbooru.backend.media

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import kotlinx.coroutines.runBlocking
import okhttp3.Dns
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import okio.Buffer
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.LibraryTestDb
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.library.libraryDb
import org.panbooru.backend.library.testPost
import org.panbooru.backend.net.DestinationOptions
import org.panbooru.backend.net.SafeClient
import org.panbooru.backend.source.GelbooruClient
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.MemorySecrets
import org.panbooru.store.exec
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35])
class ItemMediaTest {
    @get:Rule val tmp = TemporaryFolder()
    private val server = MockWebServer()
    private lateinit var t: LibraryTestDb
    private lateinit var items: ItemMedia

    @Before fun start() {
        server.start()
        t = tmp.libraryDb()
        val safe = SafeClient(DestinationOptions(), Dns.SYSTEM, testOrigin = server.url("/"))
        // A fresh client: its in-memory URL map is empty, as after a restart.
        val client = GelbooruClient(safe, MemorySecrets(), server.url("/index.php").toString())
        items = ItemMedia(t.library, MediaFiles(client, safe, DerivativeCache(tmp.newFolder())))
    }

    @After fun stop() {
        server.shutdown()
        t.close()
    }

    private fun png(w: Int, h: Int, color: Int): ByteArray {
        val bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888).apply { eraseColor(color) }
        return ByteArrayOutputStream().also { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray()
    }

    private suspend fun save(remoteId: String): String {
        val post = testPost(remoteId).copy(
            fileUrl = server.url("/images/aa/bb/$remoteId.png").toString(),
            previewUrl = server.url("/thumbnails/aa/bb/thumbnail_$remoteId.jpg").toString(),
        )
        return ((t.library.addFavorite(SaveSource.Remote(post))) as LibraryResult.Ok).value.itemId
    }

    @Test
    fun itemMediaResolvesAfterRestart() = runBlocking {
        val id = save("11")
        server.enqueue(MockResponse().setBody(Buffer().write(png(40, 20, Color.RED))))
        val file = items.get(ItemMediaKey(id, MediaKey.Variant.Preview))
        val request = server.takeRequest()
        assertEquals("/thumbnails/aa/bb/thumbnail_11.jpg", request.path)
        assertEquals("https://gelbooru.com/", request.getHeader("Referer"))
        val decoded = BitmapFactory.decodeFile(file.path)!!
        assertEquals(40, decoded.width)
        // Cached: a second load sends nothing.
        assertEquals(file, items.get(ItemMediaKey(id, MediaKey.Variant.Preview)))
        assertEquals(file, items.cached(ItemMediaKey(id, MediaKey.Variant.Preview)))
        assertEquals(1, server.requestCount)
    }

    @Test
    fun readyOriginalWinsOverRemote() = runBlocking {
        val id = save("12")
        val original = File(t.paths.originals, "ab/12.png").apply {
            parentFile!!.mkdirs()
            writeBytes(png(500, 250, Color.BLUE))
        }
        t.db.write { c ->
            c.exec(
                "insert into media_objects (id, content_hash, relative_path, mime, byte_size, verified_at, state) " +
                    "values ('m12', 'h12', 'originals/ab/12.png', 'image/png', 1, 1, 'ready')",
            )
            c.exec("update saved_items set media_id = 'm12' where id = ?", id)
        }
        assertEquals(original, items.get(ItemMediaKey(id, MediaKey.Variant.File)))
        val thumb = BitmapFactory.decodeFile(items.get(ItemMediaKey(id, MediaKey.Variant.Preview)).path)!!
        assertEquals(320, thumb.width)
        assertEquals(160, thumb.height)
        assertEquals(0, server.requestCount)
    }

    @Test
    fun unknownItemFails() = runBlocking {
        for (id in listOf("no-such-item", "../escape")) {
            val e = runCatching { items.get(ItemMediaKey(id, MediaKey.Variant.Preview)) }.exceptionOrNull()
            assertTrue(e.toString(), e is IOException)
        }
        assertEquals(0, server.requestCount)
    }

    @Test
    fun aDatabaseErrorIsAnIOException() = runBlocking {
        val id = save("14")
        t.db.write { c -> c.exec("pragma foreign_keys = off"); c.exec("drop table post_snapshots") }
        val e = runCatching { items.get(ItemMediaKey(id, MediaKey.Variant.Preview)) }.exceptionOrNull()
        assertTrue(e.toString(), e is IOException)
        assertEquals(0, server.requestCount)
    }

    @Test
    fun failedFetchHidesTheUrl() = runBlocking {
        val id = save("13")
        server.enqueue(MockResponse().setResponseCode(404))
        val e = runCatching { items.get(ItemMediaKey(id, MediaKey.Variant.Sample)) }.exceptionOrNull()
        assertTrue(e.toString(), e is IOException && "404" in e.message!! && server.hostName !in e.message!!)
        assertEquals("/images/aa/bb/13.png", server.takeRequest().path)
    }

    @Test
    fun coverPreviewReadsThePreviewFile() = runBlocking {
        val file = File(t.paths.coverPreviews, "abc.webp").apply {
            parentFile!!.mkdirs()
            writeBytes(png(4, 4, Color.GREEN))
        }
        assertEquals(file, items.coverPreview(CoverPreviewKey("abc")))
        assertTrue(runCatching { items.coverPreview(CoverPreviewKey("missing")) }.exceptionOrNull() is IOException)
    }
}
