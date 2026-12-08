package org.panbooru.backend.library

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.boolean
import kotlinx.serialization.json.double
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.junit.runner.RunWith
import org.panbooru.core.library.Rgb
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.Base64

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35])
class CoverImageTest {
    @get:Rule val tmp = TemporaryFolder()

    private val vectors: JsonObject by lazy {
        Json.parseToJsonElement(File(System.getProperty("vectorsDir"), "cover.json").readText()).jsonObject
    }

    private fun pngFile(id: String, base64: String): CoverFile =
        CoverFile(id, tmp.newFile().apply { writeBytes(Base64.getDecoder().decode(base64)) })

    private fun solid(w: Int, h: Int, color: Int): File = tmp.newFile().apply {
        val bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888).apply { eraseColor(color) }
        writeBytes(ByteArrayOutputStream().also { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray())
    }

    @Test
    fun samplesMatchVectors() {
        for ((i, s) in vectors["samples"]!!.jsonArray.withIndex()) {
            val o = s.jsonObject
            val c = o["color"]!!.jsonObject
            val expected = Rgb(c["r"]!!.jsonPrimitive.int, c["g"]!!.jsonPrimitive.int, c["b"]!!.jsonPrimitive.int)
            assertEquals("sample $i", expected, sampleBorderColor(pngFile("x", o["png"]!!.jsonPrimitive.content).file))
        }
    }

    @Test
    fun matchCasesMatchVectors() {
        for (m in vectors["matchCases"]!!.jsonArray) {
            val o = m.jsonObject
            val name = o["name"]!!.jsonPrimitive.content
            val p = o["primary"]!!.jsonObject
            val primary = pngFile(p["id"]!!.jsonPrimitive.content, p["png"]!!.jsonPrimitive.content)
            val others = o["candidates"]!!.jsonArray.map {
                pngFile(it.jsonObject["id"]!!.jsonPrimitive.content, it.jsonObject["png"]!!.jsonPrimitive.content)
            }
            val match = matchCoverColors(primary, others)
            assertNotNull(name, match)
            val expected = o["supports"]!!.jsonArray.map { it.jsonObject }
            assertEquals(name, expected.map { it["id"]!!.jsonPrimitive.content }, match!!.supports.map { it.id })
            for ((e, a) in expected.zip(match.supports)) assertEquals(name, e["distance"]!!.jsonPrimitive.double, a.distance, 1e-9)
            assertEquals(name, o["stopped"]!!.jsonPrimitive.boolean, match.stopped)
        }
    }

    @Test
    fun unreadableImageFailsTheMatch() {
        val bad = CoverFile("p", tmp.newFile().apply { writeText("not an image") })
        assertNull(matchCoverColors(bad, emptyList()))
        assertNull(sampleBorderColor(bad.file))
    }

    @Test
    fun previewFitsInside96AndIsLossless() {
        val paths = LibraryPaths(tmp.newFolder())
        assertTrue(writeCoverPreview(paths, "wide", solid(300, 150, Color.rgb(10, 200, 30))))
        val file = File(paths.coverPreviews, "wide.webp")
        val preview = BitmapFactory.decodeFile(file.path)!!
        assertEquals(96, preview.width)
        assertEquals(48, preview.height)
        assertEquals(Color.rgb(10, 200, 30), preview.getPixel(40, 20))
        // Small images keep their size; an existing preview is left alone; bad ids are refused.
        assertTrue(writeCoverPreview(paths, "small", solid(20, 30, Color.BLUE)))
        assertEquals(20, BitmapFactory.decodeFile(File(paths.coverPreviews, "small.webp").path)!!.width)
        assertFalse(writeCoverPreview(paths, "wide", solid(10, 10, Color.RED)))
        assertFalse(writeCoverPreview(paths, "../x", solid(10, 10, Color.RED)))
        assertEquals(setOf("wide.webp", "small.webp"), paths.coverPreviews.list()!!.toSet())
    }
}
