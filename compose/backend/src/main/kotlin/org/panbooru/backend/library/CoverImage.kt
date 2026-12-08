package org.panbooru.backend.library

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Build
import androidx.exifinterface.media.ExifInterface
import org.panbooru.backend.media.MAX_SOURCE_BYTES
import org.panbooru.backend.media.MAX_SOURCE_PIXELS
import org.panbooru.backend.media.exifOrientation
import org.panbooru.core.library.BORDER_FRACTION
import org.panbooru.core.library.CoverMatch
import org.panbooru.core.library.Rgb
import org.panbooru.core.library.Scored
import org.panbooru.core.library.selectSupports
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.util.UUID
import kotlin.math.floor
import kotlin.math.min

// Image half of cover.cpp (sampleBorderColor, matchCoverColors, makePreview) and writeCoverPreview
// of coverstate.cpp.

/** Edge of the stored cover preview (fit inside, never enlarged). */
internal const val COVER_PREVIEW_EDGE = 96

/** An image file standing for cover candidate [id]. */
internal data class CoverFile(val id: String, val file: File)

/** Decoded pixels, upright (EXIF applied), as non-premultiplied ARGB. */
private class Upright(val width: Int, val height: Int, val pixels: IntArray)

/**
 * Decodes the first frame of [file] at full size with EXIF orientation applied. Null when it
 * cannot be read or is over the 16 777 216-pixel decode limit (or the byte limit) of derivatives.
 */
private fun decodeUpright(file: File): Upright? {
    val bytes = try {
        if (!file.isFile || file.length() > MAX_SOURCE_BYTES) return null
        file.readBytes()
    } catch (_: IOException) {
        return null
    }
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
    if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
    if (bounds.outWidth.toLong() * bounds.outHeight > MAX_SOURCE_PIXELS) return null
    val options = BitmapFactory.Options().apply {
        inPreferredConfig = Bitmap.Config.ARGB_8888
        // Keep color channels untouched by alpha, like Qt's non-premultiplied ARGB32.
        inPremultiplied = false
    }
    val bitmap = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, options) ?: return null
    val w = bitmap.width
    val h = bitmap.height
    val stored = IntArray(w * h)
    bitmap.getPixels(stored, 0, w, 0, 0, w, h)
    bitmap.recycle()
    return orient(stored, w, h, exifOrientation(bytes))
}

/** Remaps stored pixels to upright ones for an EXIF orientation. */
private fun orient(px: IntArray, w: Int, h: Int, orientation: Int): Upright {
    val quarter = orientation in setOf(
        ExifInterface.ORIENTATION_TRANSPOSE, ExifInterface.ORIENTATION_ROTATE_90,
        ExifInterface.ORIENTATION_TRANSVERSE, ExifInterface.ORIENTATION_ROTATE_270,
    )
    val ow = if (quarter) h else w
    val oh = if (quarter) w else h
    // (x, y) upright -> index into the stored pixels.
    val at: (Int, Int) -> Int = when (orientation) {
        ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> { x, y -> y * w + (w - 1 - x) }
        ExifInterface.ORIENTATION_ROTATE_180 -> { x, y -> (h - 1 - y) * w + (w - 1 - x) }
        ExifInterface.ORIENTATION_FLIP_VERTICAL -> { x, y -> (h - 1 - y) * w + x }
        ExifInterface.ORIENTATION_TRANSPOSE -> { x, y -> x * w + y }
        ExifInterface.ORIENTATION_ROTATE_90 -> { x, y -> (h - 1 - x) * w + y }
        ExifInterface.ORIENTATION_TRANSVERSE -> { x, y -> (h - 1 - x) * w + (w - 1 - y) }
        ExifInterface.ORIENTATION_ROTATE_270 -> { x, y -> x * w + (w - 1 - y) }
        else -> return Upright(w, h, px)
    }
    val out = IntArray(ow * oh)
    for (y in 0 until oh) for (x in 0 until ow) out[y * ow + x] = px[at(x, y)]
    return Upright(ow, oh, out)
}

private fun borderInset(size: Double): Double {
    if (size <= 1) return size
    val fraction = size * BORDER_FRACTION
    if (fraction < 1) return 1.0
    return min(size / 2, fraction)
}

/** Math.round: halves round toward positive infinity. */
private fun channel(value: Double): Int = floor(value + 0.5).coerceIn(0.0, 255.0).toInt()

/** Averages the outer band of [image] (alpha dropped, not composited). */
private fun sampleBorderColor(image: Upright): Rgb? {
    val width = image.width
    val height = image.height
    if (width <= 0 || height <= 0) return null
    val insetX = borderInset(width.toDouble())
    val insetY = borderInset(height.toDouble())
    var red = 0.0
    var green = 0.0
    var blue = 0.0
    var count = 0L
    for (y in 0 until height) {
        val yEdge = y < insetY || y >= height - insetY
        for (x in 0 until width) {
            if (!yEdge && x >= insetX && x < width - insetX) continue
            val p = image.pixels[y * width + x]
            red += (p shr 16) and 0xFF
            green += (p shr 8) and 0xFF
            blue += p and 0xFF
            count++
        }
    }
    if (count == 0L) return null
    return Rgb(channel(red / count), channel(green / count), channel(blue / count))
}

/** Decodes [file] (EXIF orientation applied, first frame only, over-limit images refused) and samples it. */
internal fun sampleBorderColor(file: File): Rgb? = decodeUpright(file)?.let(::sampleBorderColor)

/**
 * Samples the primary and every other distinct candidate, then selects. Null when any image
 * cannot be read (the stored cover stays untouched).
 */
internal fun matchCoverColors(primary: CoverFile, candidates: List<CoverFile>): CoverMatch? {
    if (primary.id.isEmpty()) return null
    val seen = hashSetOf(primary.id)
    val others = ArrayList<CoverFile>()
    for (candidate in candidates) {
        if (candidate.id.isEmpty()) return null
        if (seen.add(candidate.id)) others.add(candidate)
    }
    val primaryColor = sampleBorderColor(primary.file) ?: return null
    val scored = others.map { Scored(it.id, sampleBorderColor(it.file) ?: return null) }
    return selectSupports(primaryColor, scored)
}

/** Decodes [file] and fits it inside 96x96 (never enlarged), as QSize::scaled with KeepAspectRatio. */
internal fun makePreview(file: File): Bitmap? {
    val image = decodeUpright(file) ?: return null
    val bitmap = Bitmap.createBitmap(image.pixels, image.width, image.height, Bitmap.Config.ARGB_8888)
    if (image.width <= COVER_PREVIEW_EDGE && image.height <= COVER_PREVIEW_EDGE) return bitmap
    val edge = COVER_PREVIEW_EDGE.toLong()
    val byHeight = edge * image.width / image.height
    val (w, h) = if (byHeight <= edge) byHeight to edge else edge to edge * image.height / image.width
    val scaled = Bitmap.createScaledBitmap(bitmap, w.toInt().coerceAtLeast(1), h.toInt().coerceAtLeast(1), true)
    if (scaled !== bitmap) bitmap.recycle()
    return scaled
}

private val ID_WORD = Regex("[A-Za-z0-9_-]+")

/**
 * Writes `cover-previews/<itemId>.webp` (lossless WebP) from [file] unless it exists. Written to a
 * temporary name first and renamed, so readers never see half a file. True when a file was written.
 */
internal fun writeCoverPreview(paths: LibraryPaths, itemId: String, file: File): Boolean {
    if (!ID_WORD.matches(itemId) || coverPreviewFile(paths, itemId) != null) return false
    val preview = makePreview(file) ?: return false
    paths.coverPreviews.mkdirs()
    val temp = File(paths.coverPreviews, ".cover-preview-${UUID.randomUUID()}.tmp")
    val format = if (Build.VERSION.SDK_INT >= 30) Bitmap.CompressFormat.WEBP_LOSSLESS
    else @Suppress("DEPRECATION") Bitmap.CompressFormat.WEBP // quality 100 is lossless from API 29
    val written = try {
        FileOutputStream(temp).use { preview.compress(format, 100, it) }
    } catch (_: IOException) {
        false
    } finally {
        preview.recycle()
    }
    val target = File(paths.coverPreviews, "$itemId.webp")
    if (!written || !temp.renameTo(target)) {
        temp.delete()
        return false
    }
    return true
}
