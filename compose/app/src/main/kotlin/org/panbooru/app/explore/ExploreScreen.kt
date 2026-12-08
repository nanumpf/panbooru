package org.panbooru.app.explore

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusManager
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.nestedscroll.NestedScrollConnection
import androidx.compose.ui.input.nestedscroll.NestedScrollSource
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.layout.offset
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.ImageLoader
import org.panbooru.app.SearchBarPosition
import org.panbooru.app.theme.PbColors
import kotlin.math.roundToInt

private val BAR_MARGIN = 12.dp

@Composable
fun ExploreScreen(
    vm: ExploreViewModel,
    imageLoader: ImageLoader,
    rowHeight: Int,
    position: SearchBarPosition,
    onOpen: (Int) -> Unit,
    onOpenDrawer: () -> Unit,
) {
    val s by vm.state.collectAsStateWithLifecycle()
    val items by vm.items.collectAsStateWithLifecycle()
    val density = LocalDensity.current
    val focus: FocusManager = LocalFocusManager.current
    val listState = rememberLazyListState()
    var text by remember { mutableStateOf(TextFieldValue(s.query).withText(s.query)) }
    var focused by remember { mutableStateOf(false) }
    // 0 = bar shown, barTravel = bar slid off its edge.
    var barShift by rememberSaveable { mutableFloatStateOf(0f) }
    val barTravel = with(density) { (SEARCH_BAR_HEIGHT + BAR_MARGIN * 2).toPx() } +
        with(density) { (if (position == SearchBarPosition.Bottom) WindowInsets.systemBars.asPaddingValues().calculateBottomPadding() else WindowInsets.systemBars.asPaddingValues().calculateTopPadding()).toPx() }

    LaunchedEffect(Unit) { vm.ensureStarted() }
    LaunchedEffect(rowHeight) { vm.rowHeight(rowHeight) }
    LaunchedEffect(s.generation) { if (text.text.trim() != s.query) text = text.withText(s.query) }
    // Back from the viewer: bring the last viewed post into view.
    LaunchedEffect(s.viewedIndex) {
        val i = s.viewedIndex
        if (i < 0) return@LaunchedEffect
        val row = s.rows.indexOfLast { it.firstIndex <= i }
        if (row >= 0 && listState.layoutInfo.visibleItemsInfo.none { it.index == row }) listState.scrollToItem(row)
    }
    LaunchedEffect(s.generation) { if (listState.firstVisibleItemIndex > 0 || listState.firstVisibleItemScrollOffset > 0) listState.scrollToItem(0) }

    // Load the next page once the end of the laid-out rows is within 1.5 screen heights.
    LaunchedEffect(listState) {
        snapshotFlow {
            val info = listState.layoutInfo
            val rows = s.rows
            val last = info.visibleItemsInfo.lastOrNull()
            val remaining = when {
                last == null -> 0f
                last.index >= rows.size -> 0f
                else -> last.offset + ((s.totalHeight - rows[last.index].y) * density.density).toFloat() - info.viewportEndOffset
            }
            s.paging == PageState.Idle && s.posts.isNotEmpty() && remaining < 1.5f * info.viewportSize.height
        }.collect { if (it) vm.loadMore() }
    }

    val hideOnScroll = remember(barTravel) {
        object : NestedScrollConnection {
            override fun onPreScroll(available: Offset, source: NestedScrollSource): Offset {
                barShift = (barShift - available.y).coerceIn(0f, barTravel)
                return Offset.Zero
            }
        }
    }

    val insets = WindowInsets.systemBars.asPaddingValues()
    val barSpace = SEARCH_BAR_HEIGHT + BAR_MARGIN * 2
    val padding = PaddingValues(
        top = insets.calculateTopPadding() + if (position == SearchBarPosition.Top) barSpace else 0.dp,
        bottom = insets.calculateBottomPadding() + if (position == SearchBarPosition.Bottom) barSpace else 0.dp,
    )

    Box(Modifier.fillMaxSize().nestedScroll(hideOnScroll)) {
        Gallery(
            rows = s.rows,
            items = items,
            imageLoader = imageLoader,
            onOpen = { focus.clearFocus(); onOpen(it) },
            state = listState,
            contentPadding = padding,
            modifier = Modifier.fillMaxSize().onSizeChanged { vm.width(it.width / density.density.toDouble()) },
        ) {
            item(key = "footer", contentType = 1) { Footer(s, onRetry = vm::retry) }
        }

        val shift = if (focused) 0 else barShift.roundToInt()
        SearchBar(
            value = text,
            onValueChange = {
                text = it
                vm.suggest(it.text)
            },
            onSubmit = {
                vm.submit(text.text)
                vm.clearSuggestions()
                focus.clearFocus()
                barShift = 0f
            },
            suggestions = if (focused) s.suggestions else emptyList(),
            onPick = { tag ->
                text = text.withText(completeLastToken(text.text, tag.name))
                vm.clearSuggestions()
            },
            onOpenDrawer = { focus.clearFocus(); onOpenDrawer() },
            position = position,
            onFocus = { focused = it; if (!it) vm.clearSuggestions() },
            modifier = when (position) {
                SearchBarPosition.Bottom -> Modifier.align(Alignment.BottomCenter)
                    .offset { IntOffset(0, shift) }
                    .navigationBarsPadding().imePadding()
                SearchBarPosition.Top -> Modifier.align(Alignment.TopCenter)
                    .offset { IntOffset(0, -shift) }
                    .statusBarsPadding()
            }.padding(BAR_MARGIN),
        )
    }
}

@Composable
private fun Footer(s: ExploreState, onRetry: () -> Unit) {
    val empty = s.posts.isEmpty()
    Box(
        Modifier.fillMaxWidth().padding(vertical = if (empty) 120.dp else 24.dp),
        contentAlignment = Alignment.Center,
    ) {
        when (s.paging) {
            PageState.Loading -> CircularProgressIndicator(Modifier.size(28.dp), color = PbColors.textMuted, strokeWidth = 2.5.dp)
            PageState.Failed -> Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Text(s.error?.message ?: "Loading failed", color = PbColors.red, textAlign = TextAlign.Center, modifier = Modifier.padding(horizontal = 24.dp))
                OutlinedButton(onClick = onRetry, modifier = Modifier.padding(top = 8.dp)) { Text("Retry") }
            }
            PageState.End -> if (empty) Text("No posts match this search", color = PbColors.textMuted)
            PageState.Idle -> {}
        }
    }
}
