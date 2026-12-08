package org.panbooru.app.explore

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import coil3.ImageLoader
import coil3.compose.AsyncImage
import org.panbooru.app.theme.PbColors
import org.panbooru.app.theme.SquircleShape
import org.panbooru.backend.source.MediaKey
import org.panbooru.core.GalleryTile

private val TileShape = SquircleShape()

@Composable
fun Tile(tile: GalleryTile, imageLoader: ImageLoader, onOpen: (Int) -> Unit, modifier: Modifier = Modifier) {
    Box(
        modifier
            .size(tile.width.dp, tile.height.dp)
            .clip(TileShape)
            .background(PbColors.tileBg)
            .testTag("tile-${tile.index}")
            .clickable(role = Role.Image, onClickLabel = "Open") { onOpen(tile.index) },
    ) {
        AsyncImage(
            model = MediaKey(tile.id, MediaKey.Variant.Preview),
            contentDescription = "Post ${tile.id}",
            imageLoader = imageLoader,
            contentScale = ContentScale.Crop,
            modifier = Modifier.fillMaxSize(),
        )
    }
}
