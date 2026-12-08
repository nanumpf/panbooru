package org.panbooru.app.library

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.TransformOrigin
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.ContentScale
import coil3.compose.AsyncImage
import org.panbooru.app.LocalBackend
import org.panbooru.app.theme.AlbumIcon
import org.panbooru.app.theme.SquircleShape
import org.panbooru.backend.library.Cover
import org.panbooru.backend.library.CoverFace
import org.panbooru.backend.media.CoverPreviewKey
import org.panbooru.backend.media.ItemMediaKey
import org.panbooru.backend.source.MediaKey

/** AlbumFan.qml's geometry, in its own units: a 145 x 165 sheet in a 153 x 180 box. */
private const val BOX_W = 153f
private const val BOX_H = 180f
private const val SHEET_W = 145f
private const val SHEET_H = 165f
private const val SHEET_X = 3f
private const val SHEET_RADIUS = 14f
/** How far each supporting layer (1 = nearest the primary) rises and turns. */
private val LIFT = floatArrayOf(0f, 3f, 5f, 7f)
private const val TURN_DEGREES = 2f

private val SheetFill = Color(0xFF191E27)
private val PlaceholderInk = Color(0xFF535E73)

/** What draws a cover face: the library item's thumbnail, else its stored preview, else nothing. */
fun CoverFace.imageKey(): Any? = when {
    inLibrary -> ItemMediaKey(itemId, MediaKey.Variant.Preview)
    hasPreview -> CoverPreviewKey(itemId)
    else -> null
}

/**
 * The fan cover of AlbumFan.qml: the primary face upright in front, the supporting faces behind it
 * at small stepped turns. Fills the width it is given. Empty slots are blank; no face at all
 * shows the album placeholder. [image] says what draws a face (null: nothing).
 */
@Composable
fun CoverFan(cover: Cover, modifier: Modifier = Modifier, image: (CoverFace) -> Any? = { it.imageKey() }) {
    val faces = cover.faces
    val supports = faces.drop(1).filterNotNull()
    val empty = faces.firstOrNull() == null && supports.isEmpty()
    BoxWithConstraints(modifier.fillMaxWidth().aspectRatio(BOX_W / BOX_H)) {
        val unit = maxWidth / BOX_W
        val shape = SquircleShape(unit * SHEET_RADIUS)
        val sheet = Modifier
            .offset(x = unit * SHEET_X)
            .size(unit * SHEET_W, unit * SHEET_H)
        // Farthest first, so the nearest is drawn over it.
        supports.asReversed().forEachIndexed { i, face ->
            val layer = supports.size - i
            Sheet(
                face,
                image,
                shape,
                sheet.align(Alignment.BottomStart).graphicsLayer {
                    transformOrigin = TransformOrigin(0.5f, 1f)
                    rotationZ = layer * TURN_DEGREES
                    translationY = -(unit * LIFT[layer]).toPx()
                },
            )
        }
        if (empty) {
            Box(sheet.align(Alignment.BottomStart).clip(shape).background(SheetFill), contentAlignment = Alignment.Center) {
                AlbumIcon(PlaceholderInk, size = unit * 38f)
            }
        } else {
            Sheet(faces.firstOrNull(), image, shape, sheet.align(Alignment.BottomStart))
        }
    }
}

@Composable
private fun Sheet(face: CoverFace?, image: (CoverFace) -> Any?, shape: SquircleShape, modifier: Modifier) {
    Box(modifier.clip(shape).background(SheetFill)) {
        val key = face?.let(image)
        if (key != null) {
            AsyncImage(
                model = key,
                contentDescription = null,
                imageLoader = LocalBackend.current.imageLoader,
                contentScale = ContentScale.Crop,
                modifier = Modifier.fillMaxSize(),
            )
        }
    }
}
