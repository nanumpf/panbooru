package org.panbooru.backend.media

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import androidx.exifinterface.media.ExifInterface
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.ByteArrayOutputStream
import java.io.File

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35])
class RecipesTest {
    private fun encoded(w: Int, h: Int, format: Bitmap.CompressFormat, alpha: Boolean = false): ByteArray {
        val bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        bitmap.eraseColor(if (alpha) Color.argb(128, 200, 10, 10) else Color.rgb(200, 10, 10))
        // A distinct top-left corner, to see rotation.
        for (y in 0 until h / 4) for (x in 0 until w / 4) bitmap.setPixel(x, y, Color.BLUE)
        return ByteArrayOutputStream().also { bitmap.compress(format, 95, it) }.toByteArray()
    }

    private fun isBlue(c: Int) = Color.blue(c) > 150 && Color.red(c) < 100

    private fun decode(r: Rendered) = BitmapFactory.decodeByteArray(r.bytes, 0, r.bytes.size)!!

    @Test
    fun thumbFitsAndNeverUpscales() {
        val big = render(encoded(1000, 500, Bitmap.CompressFormat.JPEG), Recipe.Thumb)!!
        assertEquals(320, big.width)
        assertEquals(160, big.height)
        assertEquals("image/jpeg", big.mime)
        assertEquals(320, decode(big).width)
        val small = render(encoded(100, 50, Bitmap.CompressFormat.JPEG), Recipe.Thumb)!!
        assertEquals(100, small.width)
        assertEquals(50, small.height)
    }

    @Test
    fun displayFitsInsideBox() {
        val r = render(encoded(3000, 1000, Bitmap.CompressFormat.PNG), Recipe.Display)!!
        assertEquals(1920, r.width)
        assertEquals(640, r.height)
        assertEquals("image/webp", r.mime)
    }

    @Test
    fun alphaThumbIsWebp() {
        val r = render(encoded(400, 400, Bitmap.CompressFormat.PNG, alpha = true), Recipe.Thumb)!!
        assertEquals("image/webp", r.mime)
        assertEquals(320, r.width)
    }

    @Test
    fun exifRotationApplied() {
        val file = File.createTempFile("exif", ".jpg")
        file.writeBytes(encoded(200, 100, Bitmap.CompressFormat.JPEG))
        ExifInterface(file).apply {
            setAttribute(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_ROTATE_90.toString())
            saveAttributes()
        }
        val r = render(file.readBytes(), Recipe.Thumb)!!
        file.delete()
        assertEquals(100, r.width)
        assertEquals(200, r.height)
        // Rotated 90 degrees clockwise: the blue top-left corner is now top-right.
        val out = decode(r)
        assertTrue("top-right is blue", isBlue(out.getPixel(95, 5)))
        assertFalse("top-left is red", isBlue(out.getPixel(5, 5)))
    }

    @Test
    fun oversizedRefused() {
        assertNull(render(encoded(5000, 5000, Bitmap.CompressFormat.PNG), Recipe.Thumb))
    }

    @Test
    fun largeJpegIsDecodedSampled() {
        // 25 MP JPEG: over the 16.7 MP cap, but JPEGs decode scaled down, so it is allowed.
        assertNotNull(render(encoded(5000, 5000, Bitmap.CompressFormat.JPEG), Recipe.Thumb))
    }

    @Test
    fun garbageRefused() {
        assertNull(render(ByteArray(100) { it.toByte() }, Recipe.Thumb))
    }
}
