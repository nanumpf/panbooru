package org.panbooru.app.viewer

import androidx.activity.compose.PredictiveBackHandler
import androidx.compose.animation.core.Animatable
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Spacer
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.gallery.PostList
import org.panbooru.app.library.AlbumPicker
import org.panbooru.app.library.toggleFavorite
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.theme.AlbumIcon
import org.panbooru.app.theme.HeartIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.SaveSource
import kotlin.math.max
import kotlin.math.min

/**
 * Full-screen pager over a [PostList] (Explore's search, Favorites, an album). Swipe down
 * (unzoomed) or back closes; predictive back shrinks the page while the gesture runs. The chrome
 * favorites the post and opens the album picker; [onTag] searches a tag from the info sheet.
 * With [closeWhenEmpty] (Favorites, an album) the viewer closes when its list empties under it.
 */
@Composable
fun ViewerScreen(
    start: Int,
    list: PostList,
    onClose: () -> Unit,
    onTag: (String) -> Unit,
    onViewed: (Int) -> Unit = {},
    closeWhenEmpty: Boolean = false,
) {
    val items by list.items.collectAsStateWithLifecycle()
    val backend = LocalBackend.current
    val toaster = LocalToaster.current
    val libraryState by backend.libraryState.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()
    val density = LocalDensity.current
    val pager = rememberPagerState(initialPage = start) { items.size }
    var zoomed by remember { mutableStateOf(false) }
    var info by remember { mutableStateOf(false) }
    var albumFor by remember { mutableStateOf<SaveSource?>(null) }
    var favoriteBusy by remember { mutableStateOf(false) }
    var backProgress by remember { mutableFloatStateOf(0f) }
    val drag = remember { Animatable(0f) }
    val closeDistance = with(density) { 140.dp.toPx() }

    LaunchedEffect(pager) {
        snapshotFlow { items.size to (pager.currentPage >= items.size - 3) }
            .collect { (_, nearEnd) -> if (nearEnd) list.loadMore() }
    }
    LaunchedEffect(pager) { snapshotFlow { pager.settledPage }.collect { onViewed(it); zoomed = false } }
    // The list emptied under the viewer (the last favorite taken out): nothing is left to show.
    // Undo stays on the toast. Not after a tag search, which leaves on its own.
    var searchedTag by remember { mutableStateOf(false) }
    val close by rememberUpdatedState(onClose)
    if (closeWhenEmpty) {
        LaunchedEffect(list) {
            var seen = false
            snapshotFlow { items.isEmpty() }.collect { empty ->
                if (!empty) seen = true else if (seen && !searchedTag) close()
            }
        }
    }

    PredictiveBackHandler(enabled = !info && albumFor == null) { progress ->
        try {
            progress.collect { backProgress = it.progress }
            onClose()
        } catch (e: CancellationException) {
            backProgress = 0f
            throw e
        }
    }

    val dragFraction = min(1f, drag.value / (closeDistance * 2.5f))
    val shrink = max(backProgress, dragFraction)
    Box(
        Modifier
            .fillMaxSize()
            .background(Color.Black.copy(alpha = 1f - 0.85f * shrink))
            .testTag("viewer")
            .draggable(
                state = rememberDraggableState { scope.launch { drag.snapTo(max(0f, drag.value + it)) } },
                orientation = Orientation.Vertical,
                enabled = !zoomed,
                onDragStopped = { velocity ->
                    if (drag.value > closeDistance || velocity > 2500f) onClose()
                    else drag.animateTo(0f)
                },
            ),
    ) {
        HorizontalPager(
            state = pager,
            key = { items.getOrNull(it)?.key ?: it },
            beyondViewportPageCount = 1,
            userScrollEnabled = !zoomed,
            modifier = Modifier.fillMaxSize().graphicsLayer {
                translationY = drag.value
                val scale = 1f - 0.15f * shrink
                scaleX = scale
                scaleY = scale
            },
        ) { page ->
            val item = items.getOrNull(page) ?: return@HorizontalPager
            val description = "Post ${item.remoteId}"
            Box(Modifier.fillMaxSize().testTag("page-$page")) {
                if (item.isVideo) {
                    VideoPage(item.full, item.thumb, description, active = pager.settledPage == page, fetch = backend::mediaFile, imageLoader = backend.imageLoader)
                } else {
                    ImagePage(item.full, description, backend.imageLoader, onZoomed = { if (pager.settledPage == page) zoomed = it })
                }
            }
        }

        val current = items.getOrNull(pager.currentPage)
        if (shrink == 0f) {
            Row(
                Modifier.fillMaxWidth().statusBarsPadding().padding(8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                ChromeButton("Close", Modifier.testTag("close"), onClose) { Text("✕", color = PbColors.text) }
                Spacer(Modifier.weight(1f))
                when (val library = libraryState) {
                    // The library's actions give way to why they cannot work.
                    is LibraryState.Failed -> Text(
                        library.message,
                        color = PbColors.red,
                        modifier = Modifier.weight(3f, fill = false)
                            .background(PbColors.glassBg.copy(alpha = 0.55f), CircleShape)
                            .padding(horizontal = 14.dp, vertical = 10.dp),
                    )
                    is LibraryState.Ready -> if (current != null) {
                        val page = pager.currentPage
                        ChromeButton("Add to album", Modifier.testTag("album"), onClick = {
                            albumFor = list.saveSourceOf(page)
                            if (albumFor == null) toaster.show("Post could not be saved")
                        }) { AlbumIcon(PbColors.text) }
                        ChromeButton(
                            if (current.favorite) "Unfavorite" else "Favorite",
                            Modifier.testTag(if (current.favorite) "favorite-filled" else "favorite"),
                            enabled = !favoriteBusy,
                            onClick = {
                                favoriteBusy = true
                                scope.launch {
                                    try {
                                        toggleFavorite(library.library, list, page, toaster)
                                    } finally {
                                        favoriteBusy = false
                                    }
                                }
                            },
                        ) { HeartIcon(current.favorite, if (current.favorite) PbColors.red else PbColors.text) }
                    }
                    // Opening: nothing to act on yet.
                    LibraryState.Opening -> {}
                }
                ChromeButton("Info", Modifier.testTag("info"), onClick = { info = true }) { Text("ⓘ", color = PbColors.text) }
            }
        }
    }

    val current = items.getOrNull(pager.currentPage)
    if (info && current != null) {
        InfoSheet(
            list = list,
            index = pager.currentPage,
            onTag = { tag ->
                info = false
                searchedTag = true
                onTag(tag)
            },
            onDismiss = { info = false },
        )
    }
    albumFor?.let { post -> AlbumPicker(post, onDismiss = { albumFor = null }) }
}

@Composable
private fun ChromeButton(
    label: String,
    modifier: Modifier,
    onClick: () -> Unit,
    enabled: Boolean = true,
    content: @Composable () -> Unit,
) {
    Box(
        modifier
            .clip(CircleShape)
            .background(PbColors.glassBg.copy(alpha = 0.55f))
            .clickable(enabled = enabled, onClickLabel = label, role = Role.Button, onClick = onClick)
            .semantics { contentDescription = label }
            .padding(horizontal = 14.dp, vertical = 10.dp),
        contentAlignment = Alignment.Center,
    ) { content() }
}
