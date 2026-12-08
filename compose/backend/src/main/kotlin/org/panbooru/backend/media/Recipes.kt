package org.panbooru.backend.media

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.os.Build
import androidx.exifinterface.media.ExifInterface
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import kotlin.math.min
import kotlin.math.roundToInt

// Port of src/backend/media/derivativerender.cpp (docs/NATIVE-PLAN.md section 5).

enum class Recipe(val dirName: String, val boxWidth: Int, val boxHeight: Int) {
    Thumb("thumb", 320, 320),
    Display("display", 1920, 1080),
}

/** Sources over this many pixels or bytes are refused for derivative work. */
const val MAX_SOURCE_PIXELS = 16_777_216L
/** JPEGs bigger than the recipe decode sampled down, never at full size; they get this cap instead. */
const val MAX_SCALED_JPEG_PIXELS = 268_435_456L
const val MAX_SOURCE_BYTES = 32L * 1024 * 1024

class Rendered(val bytes: ByteArray, val mime: String, val width: Int, val height: Int) {
    val extension get() = if (mime == "image/jpeg") "jpg" else "webp"
}

private data class Size(val width: Int, val height: Int)

private fun fitInside(size: Size, recipe: Recipe): Size {
    if (size.width <= recipe.boxWidth && size.height <= recipe.boxHeight) return size // never upscale
    val scale = min(recipe.boxWidth.toDouble() / size.width, recipe.boxHeight.toDouble() / size.height)
    return Size(maxOf(1, (size.width * scale).roundToInt()), maxOf(1, (size.height * scale).roundToInt()))
}

internal fun exifOrientation(source: ByteArray): Int = try {
    ExifInterface(ByteArrayInputStream(source)).getAttributeInt(ExifInterface.TAG_ORIENTATION, ExifInterface.ORIENTATION_NORMAL)
} catch (_: IOException) {
    ExifInterface.ORIENTATION_NORMAL
} catch (_: RuntimeException) {
    ExifInterface.ORIENTATION_NORMAL
}

/** The matrix that turns stored pixels upright for an EXIF orientation. */
private fun orientationMatrix(orientation: Int): Matrix? {
    val m = Matrix()
    when (orientation) {
        ExifInterface.ORIENTATION_FLIP_HORIZONTAL -> m.setScale(-1f, 1f)
        ExifInterface.ORIENTATION_ROTATE_180 -> m.setRotate(180f)
        ExifInterface.ORIENTATION_FLIP_VERTICAL -> m.setScale(1f, -1f)
        ExifInterface.ORIENTATION_TRANSPOSE -> { m.setRotate(90f); m.postScale(-1f, 1f) }
        ExifInterface.ORIENTATION_ROTATE_90 -> m.setRotate(90f)
        ExifInterface.ORIENTATION_TRANSVERSE -> { m.setRotate(-90f); m.postScale(-1f, 1f) }
        ExifInterface.ORIENTATION_ROTATE_270 -> m.setRotate(-90f)
        else -> return null
    }
    return m
}

/**
 * Renders [recipe] from an encoded image: EXIF orientation applied, fitted inside the recipe box
 * without upscaling, first frame only for animated sources. Opaque thumbs are JPEG q85, everything
 * else WebP q75. Returns null for sources that are too large or cannot be decoded.
 */
fun render(source: ByteArray, recipe: Recipe): Rendered? {
    if (source.size > MAX_SOURCE_BYTES) return null
    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    BitmapFactory.decodeByteArray(source, 0, source.size, bounds)
    if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return null
    val stored = Size(bounds.outWidth, bounds.outHeight)
    val orientation = exifOrientation(source)
    val quarter = orientation in setOf(
        ExifInterface.ORIENTATION_TRANSPOSE, ExifInterface.ORIENTATION_ROTATE_90,
        ExifInterface.ORIENTATION_TRANSVERSE, ExifInterface.ORIENTATION_ROTATE_270,
    )
    val oriented = if (quarter) Size(stored.height, stored.width) else stored
    val target = fitInside(oriented, recipe)
    val storedTarget = if (quarter) Size(target.height, target.width) else target
    val scaledJpeg = bounds.outMimeType == "image/jpeg" && target != oriented
    val pixels = stored.width.toLong() * stored.height
    if (pixels > if (scaledJpeg) MAX_SCALED_JPEG_PIXELS else MAX_SOURCE_PIXELS) return null

    // The largest power of two that still decodes at or above the target size.
    var sample = 1
    while (stored.width / (sample * 2) >= storedTarget.width && stored.height / (sample * 2) >= storedTarget.height) sample *= 2
    val decoded = BitmapFactory.decodeByteArray(
        source, 0, source.size,
        BitmapFactory.Options().apply { inSampleSize = sample },
    ) ?: return null
    if (decoded.width.toLong() * decoded.height > MAX_SOURCE_PIXELS) return null

    val matrix = orientationMatrix(orientation) ?: Matrix()
    matrix.preScale(storedTarget.width.toFloat() / decoded.width, storedTarget.height.toFloat() / decoded.height)
    val image = if (matrix.isIdentity) decoded
    else Bitmap.createBitmap(decoded, 0, 0, decoded.width, decoded.height, matrix, true)

    val jpeg = recipe == Recipe.Thumb && !image.hasAlpha()
    val out = ByteArrayOutputStream()
    val format = when {
        jpeg -> Bitmap.CompressFormat.JPEG
        Build.VERSION.SDK_INT >= 30 -> Bitmap.CompressFormat.WEBP_LOSSY
        else -> @Suppress("DEPRECATION") Bitmap.CompressFormat.WEBP
    }
    if (!image.compress(format, if (jpeg) 85 else 75, out)) return null
    return Rendered(out.toByteArray(), if (jpeg) "image/jpeg" else "image/webp", image.width, image.height)
}
