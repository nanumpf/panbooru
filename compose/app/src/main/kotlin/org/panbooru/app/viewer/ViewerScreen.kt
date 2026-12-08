package org.panbooru.app.viewer

import androidx.activity.compose.PredictiveBackHandler
import androidx.compose.animation.core.Animatable
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.Orientation
import androidx.compose.foundation.gestures.draggable
import androidx.compose.foundation.gestures.rememberDraggableState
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
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Spacer
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import org.panbooru.app.LocalBackend
import org.panbooru.app.explore.ExploreViewModel
import org.panbooru.app.explore.PageState
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.MediaType
import kotlin.math.max
import kotlin.math.min

/**
 * Full-screen pager over Explore's posts. Swipe down (unzoomed) or back closes; predictive back
 * shrinks the page while the gesture runs.
 */
@Composable
fun ViewerScreen(start: Int, explore: ExploreViewModel, onClose: () -> Unit) {
    val s by explore.state.collectAsStateWithLifecycle()
    val backend = LocalBackend.current
    val scope = rememberCoroutineScope()
    val density = LocalDensity.current
    val pager = rememberPagerState(initialPage = start) { s.posts.size }
    var zoomed by remember { mutableStateOf(false) }
    var info by remember { mutableStateOf(false) }
    var backProgress by remember { mutableFloatStateOf(0f) }
    val drag = remember { Animatable(0f) }
    val closeDistance = with(density) { 140.dp.toPx() }

    LaunchedEffect(pager) {
        snapshotFlow { pager.currentPage >= s.posts.size - 3 && s.paging == PageState.Idle }
            .collect { if (it) explore.loadMore() }
    }
    LaunchedEffect(pager) { snapshotFlow { pager.settledPage }.collect { explore.viewed(it); zoomed = false } }

    PredictiveBackHandler(enabled = !info) { progress ->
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
            key = { s.posts.getOrNull(it)?.id ?: it },
            beyondViewportPageCount = 1,
            userScrollEnabled = !zoomed,
            modifier = Modifier.fillMaxSize().graphicsLayer {
                translationY = drag.value
                val scale = 1f - 0.15f * shrink
                scaleX = scale
                scaleY = scale
            },
        ) { page ->
            val post = s.posts.getOrNull(page) ?: return@HorizontalPager
            Box(Modifier.fillMaxSize().testTag("page-$page")) {
                when (post.mediaType) {
                    MediaType.Video -> VideoPage(post.id, active = pager.settledPage == page, files = backend.media, imageLoader = backend.imageLoader)
                    MediaType.Animated -> ImagePage(MediaKey(post.id, MediaKey.Variant.File), backend.imageLoader, onZoomed = { if (pager.settledPage == page) zoomed = it })
                    MediaType.Image -> ImagePage(MediaKey(post.id, MediaKey.Variant.Sample), backend.imageLoader, onZoomed = { if (pager.settledPage == page) zoomed = it })
                }
            }
        }

        if (shrink == 0f) {
            Row(Modifier.fillMaxWidth().statusBarsPadding().padding(8.dp), verticalAlignment = Alignment.CenterVertically) {
                ChromeButton("✕", "Close", Modifier.testTag("close"), onClose)
                Spacer(Modifier.weight(1f))
                ChromeButton("ⓘ", "Info", Modifier.testTag("info")) { info = true }
            }
        }
    }

    val current = s.posts.getOrNull(pager.currentPage)
    if (info && current != null) {
        InfoSheet(
            post = current,
            onTag = { tag ->
                info = false
                explore.submit(tag)
                onClose()
            },
            onDismiss = { info = false },
        )
    }
}

@Composable
private fun ChromeButton(glyph: String, label: String, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier
            .clip(CircleShape)
            .background(PbColors.glassBg.copy(alpha = 0.55f))
            .clickable(onClickLabel = label, role = Role.Button, onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 10.dp),
        contentAlignment = Alignment.Center,
    ) { Text(glyph, color = PbColors.text) }
}
