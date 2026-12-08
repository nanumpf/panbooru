package org.panbooru.app.explore

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import coil3.ImageLoader
import coil3.compose.AsyncImage
import org.panbooru.app.gallery.GalleryItem
import org.panbooru.app.theme.HeartIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.app.theme.SquircleShape
import org.panbooru.core.GalleryTile

private val TileShape = SquircleShape()

/** The dark glass of a tile action (`TileAction` in GalleryTile.qml). */
private val ActionFill = Color(0x9C10131C)

/**
 * One gallery tile: the [item]'s thumbnail, and while it is a favorite (with [hearts] on) the
 * filled heart that GalleryTile.qml keeps visible in its top-right corner.
 */
@Composable
fun Tile(
    tile: GalleryTile,
    item: GalleryItem?,
    imageLoader: ImageLoader,
    onOpen: (Int) -> Unit,
    hearts: Boolean = true,
    modifier: Modifier = Modifier,
) {
    Box(
        modifier
            .size(tile.width.dp, tile.height.dp)
            .clip(TileShape)
            .background(PbColors.tileBg)
            .testTag("tile-${tile.index}")
            .clickable(role = Role.Image, onClickLabel = "Open") { onOpen(tile.index) },
    ) {
        if (item != null) {
            AsyncImage(
                model = item.thumb,
                contentDescription = "Post ${item.remoteId}",
                imageLoader = imageLoader,
                contentScale = ContentScale.Crop,
                modifier = Modifier.fillMaxSize(),
            )
        }
        if (hearts && item?.favorite == true) {
            Box(
                Modifier
                    .align(Alignment.TopEnd)
                    .padding(7.dp)
                    .size(29.dp)
                    .background(ActionFill, RoundedCornerShape(9.dp))
                    .semantics { contentDescription = "Favorite" }
                    .testTag("tile-heart-${tile.index}"),
                contentAlignment = Alignment.Center,
            ) { HeartIcon(filled = true, color = PbColors.red, size = 16.dp) }
        }
    }
}
