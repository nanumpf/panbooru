package org.panbooru.backend.library

import android.graphics.Bitmap
import android.graphics.Color
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.panbooru.backend.source.MediaKey
import org.panbooru.core.library.AppliedSearch
import org.panbooru.store.exec
import org.panbooru.store.query
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicInteger

/** Item images by id, as solid PNGs; [delayMs] slows each lookup so overlapping work would show. */
private class FakeImages(private val dir: File) : CoverImages {
    val files = ConcurrentHashMap<String, File>()
    var delayMs = 0L
    val active = AtomicInteger()
    val maxActive = AtomicInteger()

    fun color(id: String, color: Int) {
        val bitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888).apply { eraseColor(color) }
        files[id] = File(dir, "$id.png").apply {
            writeBytes(ByteArrayOutputStream().also { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray())
        }
    }

    override suspend fun item(itemId: String): File? {
        maxActive.accumulateAndGet(active.incrementAndGet(), ::maxOf)
        try {
            if (delayMs > 0) delay(delayMs)
            return files[itemId]
        } finally {
            active.decrementAndGet()
        }
    }

    val remoteCalls = mutableListOf<String>()

    override suspend fun remote(key: MediaKey): File? {
        synchronized(remoteCalls) { remoteCalls += key.postId }
        return files[key.postId]
    }
}

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35])
class CoverWorkerTest {
    @get:Rule val folder = TemporaryFolder()
    private lateinit var t: LibraryTestDb
    private lateinit var images: FakeImages
    private lateinit var worker: CoverWorker

    @Before fun setUp() {
        t = folder.libraryDb()
        images = FakeImages(folder.newFolder())
        worker = CoverWorker(t.library, images)
    }

    @After fun tearDown() = t.close()

    private fun <T> ok(r: LibraryResult<T>): T = (r as LibraryResult.Ok).value

    private suspend fun settle() = withTimeout(10_000) { worker.idle.first { it } }

    /** A library item (a favorite, so saving it starts no cover work) with a solid [color]. */
    private suspend fun item(remoteId: String, color: Int): String {
        val id = ok(t.library.addFavorite(SaveSource.Remote(testPost(remoteId, "$remoteId.jpg")))).itemId
        images.color(id, color)
        return id
    }

    /** Adds [itemId] to [album]; the clock moves on, so members keep the order they were added in. */
    private suspend fun join(album: String, itemId: String) {
        t.now += 10
        ok(t.library.addAlbumItem(album, SaveSource.Item(itemId)))
    }

    private suspend fun cover(table: String, id: String): List<String?> = t.db.read { c ->
        c.query(
            "select cover_saved, cover_auto_stopped, cover_primary, cover_support_1, cover_support_2, cover_support_3 from $table where id = ?",
            id,
        ) { st -> (0 until 6).map { if (st.isNull(it)) null else st.getText(it) } }.first()
    }

    @Test
    fun automaticAlbumCoverGetsUpdatedSupports() = runBlocking {
        val album = ok(t.library.createAlbum("A")).id
        val red = item("1", Color.rgb(255, 0, 0))
        val near = item("2", Color.rgb(250, 0, 0))
        val mid = item("3", Color.rgb(200, 0, 0))
        val far = item("4", Color.rgb(0, 0, 255))
        val blue = item("5", Color.rgb(0, 0, 250))
        for (id in listOf(red, near, mid, far)) join(album, id)
        settle()
        assertEquals(listOf("0", "0", red, near, mid, far), cover("albums", album))
        join(album, blue)
        settle()
        assertEquals(listOf("0", "0", red, near, mid, blue), cover("albums", album))
        // Previews exist for the cover's faces only, and the album shows them.
        assertEquals(setOf(red, near, mid, far, blue).filter { it != far }.map { "$it.webp" }.toSet(),
            t.paths.coverPreviews.list()!!.toSet())
        assertTrue(ok(t.library.albumPage(album, "", "")).album.cover.faces.all { it!!.hasPreview })
    }

    @Test
    fun closeSupportsStopTheCover() = runBlocking {
        val album = ok(t.library.createAlbum("A")).id
        val ids = listOf(255, 250, 245, 240).mapIndexed { i, r -> item("$i", Color.rgb(r, 0, 0)) }
        for (id in ids) join(album, id)
        settle()
        assertEquals(listOf("0", "1") + ids, cover("albums", album))
        // Stopped: a further, distant item changes nothing.
        join(album, item("9", Color.BLUE))
        settle()
        assertEquals(listOf("0", "1") + ids, cover("albums", album))
    }

    @Test
    fun manualAndStoppedCoversStayPut() = runBlocking {
        val manual = ok(t.library.createAlbum("Manual")).id
        val stopped = ok(t.library.createAlbum("Stopped")).id
        val ids = listOf(Color.RED, Color.GREEN, Color.BLUE, Color.YELLOW, Color.CYAN).mapIndexed { i, c -> item("$i", c) }
        join(manual, ids[0])
        ok(t.library.setAlbumCover(manual, listOf(ids[0], null, null, null)))
        settle()
        // The manual cover's face got a preview file.
        assertTrue(File(t.paths.coverPreviews, "${ids[0]}.webp").exists())
        t.db.write { it.exec("update albums set cover_auto_stopped = 1 where id = ?", stopped) }
        for (id in ids.drop(1)) join(manual, id)
        for (id in ids) join(stopped, id)
        settle()
        assertEquals(listOf("1", "0", ids[0], null, null, null), cover("albums", manual))
        assertEquals(listOf("0", "1", null, null, null, null), cover("albums", stopped))
    }

    @Test
    fun twoRefreshesOfTheSameAlbumSerialise() = runBlocking {
        val album = ok(t.library.createAlbum("A")).id
        val ids = listOf(Color.RED, Color.GREEN, Color.BLUE, Color.YELLOW).mapIndexed { i, c -> item("$i", c) }
        for (id in ids) join(album, id)
        settle()
        images.delayMs = 20
        images.maxActive.set(0)
        worker.refreshAlbum(album)
        worker.refreshAlbum(album)
        settle()
        assertEquals(1, images.maxActive.get())
        // A different album runs side by side.
        val other = ok(t.library.createAlbum("B")).id
        t.db.write { c -> for (id in ids) c.exec("insert into album_items (album_id, item_id, added_at) values (?, ?, 1)", other, id) }
        images.maxActive.set(0)
        worker.refreshAlbum(album)
        worker.refreshAlbum(other)
        settle()
        assertEquals(2, images.maxActive.get())
    }

    @Test
    fun savedSearchCoverTakesFirstResultAsPrimary() = runBlocking {
        val saved = ok(t.library.createSavedSearch(AppliedSearch("cat", listOf("General"), listOf("Images"), "Newest"), "search", null)).id
        val colors = listOf(Color.RED, Color.rgb(250, 0, 0), Color.GREEN, Color.BLUE, Color.rgb(240, 0, 0))
        val results = colors.mapIndexed { i, c ->
            images.color("${100 + i}", c)
            CoverCandidate("${100 + i}", MediaKey("${100 + i}", MediaKey.Variant.Preview))
        }
        worker.refreshSavedSearch(saved, results)
        settle()
        assertEquals(listOf("0", "0", "100", "101", "104", "102"), cover("saved_searches", saved))
    }
    @Test
    fun sweepKeepsAPreviewWhoseHoldEndsAfterTheReferencesWereRead() = runBlocking {
        val file = File(t.paths.coverPreviews.apply { mkdirs() }, "x.webp").apply { writeText("p") }
        t.paths.holdPreviews(listOf("x"))
        // The worker commits its reference and releases the hold after the sweep read the references.
        t.paths.afterReferencedQuery = { t.paths.releasePreviews(listOf("x")) }
        t.db.read { c -> c.releaseUnreferencedCoverPreviews(t.paths) }
        assertTrue(file.exists())
        // Unheld and unreferenced: the next sweep removes it.
        t.paths.afterReferencedQuery = {}
        t.db.read { c -> c.releaseUnreferencedCoverPreviews(t.paths) }
        assertTrue(!file.exists())
    }

    @Test
    fun failedRemoteImagesAreNotFetchedTwice() = runBlocking {
        val saved = ok(t.library.createSavedSearch(AppliedSearch("cat", listOf("General"), listOf("Images"), "Newest"), "search", null)).id
        val ids = listOf("1", "2", "3", "4")
        ids.forEach { images.color(it, Color.RED) }
        val results = (ids + "9" + "9").map { CoverCandidate(it, MediaKey(it, MediaKey.Variant.Preview)) }
        worker.refreshSavedSearch(saved, results)
        settle()
        assertEquals(1, images.remoteCalls.count { it == "9" })
    }

    @Test
    fun cancelledWorkStillEndsIdle(): Unit = runBlocking {
        val scope = kotlinx.coroutines.CoroutineScope(kotlinx.coroutines.SupervisorJob() + kotlinx.coroutines.Dispatchers.Default)
        val cancellable = CoverWorker(t.library, images, scope)
        val album = ok(t.library.createAlbum("A")).id
        val ids = listOf(Color.RED, Color.GREEN, Color.BLUE, Color.YELLOW).mapIndexed { i, c -> item("$i", c) }
        t.db.write { c -> for (id in ids) c.exec("insert into album_items (album_id, item_id, added_at) values (?, ?, 1)", album, id) }
        images.delayMs = 10_000
        cancellable.refreshAlbum(album)
        cancellable.refreshAlbum(album)
        withTimeout(5_000) { while (images.active.get() == 0) delay(5) }
        scope.coroutineContext[kotlinx.coroutines.Job]!!.cancel()
        withTimeout(5_000) { cancellable.idle.first { it } }
    }
}
