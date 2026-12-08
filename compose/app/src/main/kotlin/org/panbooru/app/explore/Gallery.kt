package org.panbooru.app.explore

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.LazyListState
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import coil3.ImageLoader
import org.panbooru.app.gallery.GalleryItem
import org.panbooru.core.GalleryRow
import org.panbooru.core.THUMBNAIL_GAP

/**
 * Justified rows from [org.panbooru.core.GalleryLayout] (dp): one lazy item per row, keyed by its
 * first post, tiles placed at the layout's x positions. Each item includes the gap below its row.
 * [items] are the posts the rows lay out, by index; [hearts] marks favorites (off in Favorites).
 */
@Composable
fun Gallery(
    rows: List<GalleryRow>,
    items: List<GalleryItem>,
    imageLoader: ImageLoader,
    onOpen: (Int) -> Unit,
    modifier: Modifier = Modifier,
    state: LazyListState = rememberLazyListState(),
    contentPadding: PaddingValues = PaddingValues(),
    hearts: Boolean = true,
    footer: LazyListScope.() -> Unit = {},
) {
    LazyColumn(modifier, state = state, contentPadding = contentPadding) {
        items(rows, key = { it.firstIndex }, contentType = { 0 }) { row ->
            Box(Modifier.fillMaxWidth().height((row.height + THUMBNAIL_GAP).dp)) {
                for (tile in row.tiles) {
                    Tile(tile, items.getOrNull(tile.index), imageLoader, onOpen, hearts, Modifier.offset(x = tile.x.dp))
                }
            }
        }
        footer()
    }
}
