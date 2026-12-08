package org.panbooru.app.viewer

import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Modifier
import coil3.ImageLoader
import me.saket.telephoto.zoomable.coil3.ZoomableAsyncImage
import me.saket.telephoto.zoomable.rememberZoomableImageState

/**
 * A zoomable image (double-tap zooms) of [key], a media key for the image loader. Reports whether
 * it is zoomed, so swipe-down can stay off.
 */
@Composable
fun ImagePage(key: Any, description: String, imageLoader: ImageLoader, onZoomed: (Boolean) -> Unit, modifier: Modifier = Modifier) {
    val state = rememberZoomableImageState()
    LaunchedEffect(state) {
        snapshotFlow { (state.zoomableState.zoomFraction ?: 0f) > 0.01f }.collect(onZoomed)
    }
    ZoomableAsyncImage(
        model = key,
        contentDescription = description,
        imageLoader = imageLoader,
        state = state,
        modifier = modifier.fillMaxSize(),
    )
}
