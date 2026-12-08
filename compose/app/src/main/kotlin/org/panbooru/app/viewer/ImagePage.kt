package org.panbooru.app.viewer

import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Modifier
import coil3.ImageLoader
import me.saket.telephoto.zoomable.coil3.ZoomableAsyncImage
import me.saket.telephoto.zoomable.rememberZoomableImageState
import org.panbooru.backend.source.MediaKey

/** A zoomable image (double-tap zooms). Reports whether it is zoomed, so swipe-down can stay off. */
@Composable
fun ImagePage(key: MediaKey, imageLoader: ImageLoader, onZoomed: (Boolean) -> Unit, modifier: Modifier = Modifier) {
    val state = rememberZoomableImageState()
    LaunchedEffect(state) {
        snapshotFlow { (state.zoomableState.zoomFraction ?: 0f) > 0.01f }.collect(onZoomed)
    }
    ZoomableAsyncImage(
        model = key,
        contentDescription = "Post ${key.postId}",
        imageLoader = imageLoader,
        state = state,
        modifier = modifier.fillMaxSize(),
    )
}
