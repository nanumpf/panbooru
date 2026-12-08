package org.panbooru.app.library

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.ImageLoader
import org.panbooru.app.explore.Gallery
import org.panbooru.app.explore.categoryColor
import org.panbooru.app.explore.completeLastToken
import org.panbooru.app.explore.withText
import org.panbooru.app.shell.ListId
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.TagSuggestion
import org.panbooru.core.library.COLLECTION_SORTS

private val FieldShape = RoundedCornerShape(12.dp)

/** A screen's top row: a 48 dp [leading] button, the [title] and the [actions]. */
@Composable
fun ScreenTopBar(leading: @Composable () -> Unit, title: @Composable RowScope.() -> Unit, actions: @Composable RowScope.() -> Unit = {}) {
    Row(
        Modifier.fillMaxWidth().statusBarsPadding().height(56.dp).padding(horizontal = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        leading()
        Row(Modifier.weight(1f).padding(start = 4.dp), verticalAlignment = Alignment.CenterVertically) { title() }
        actions()
    }
}

/** A heading as the top bar shows it (CollectionView.qml's 22 px title). */
@Composable
fun ScreenTitle(text: String, modifier: Modifier = Modifier) {
    Text(text, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = modifier)
}

/**
 * Favorites or an album (CollectionView.qml in one column): [topBar], the local search with tag
 * suggestions and the sort, then the gallery. A query local search cannot run shows its
 * explanation instead of results.
 */
@Composable
fun CollectionScreen(
    vm: CollectionViewModel,
    imageLoader: ImageLoader,
    rowHeight: Int,
    onOpen: (Int) -> Unit,
    topBar: @Composable () -> Unit,
) {
    val s by vm.state.collectAsStateWithLifecycle()
    val items by vm.items.collectAsStateWithLifecycle()
    val density = LocalDensity.current
    val focus = LocalFocusManager.current
    val listState = rememberLazyListState()
    var text by remember { mutableStateOf(TextFieldValue(s.query).withText(s.query)) }
    var focused by remember { mutableStateOf(false) }
    var headerHeight by remember { mutableIntStateOf(0) }

    LaunchedEffect(rowHeight) { vm.rowHeight(rowHeight) }
    LaunchedEffect(s.generation) {
        if (text.text.trim() != s.query) text = text.withText(s.query)
        if (listState.firstVisibleItemIndex > 0 || listState.firstVisibleItemScrollOffset > 0) listState.scrollToItem(0)
    }
    // Back from the viewer: bring the last viewed post into view.
    LaunchedEffect(s.viewedIndex) {
        val i = s.viewedIndex
        if (i < 0) return@LaunchedEffect
        val row = s.rows.indexOfLast { it.firstIndex <= i }
        if (row >= 0 && listState.layoutInfo.visibleItemsInfo.none { it.index == row }) listState.scrollToItem(row)
    }

    Box(Modifier.fillMaxSize()) {
        Column(Modifier.fillMaxSize()) {
            Column(Modifier.fillMaxWidth().onSizeChanged { headerHeight = it.height }) {
                topBar()
                Row(
                    Modifier.fillMaxWidth().padding(start = 12.dp, end = 12.dp, bottom = 8.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    SearchField(
                        value = text,
                        onValueChange = {
                            text = it
                            vm.suggest(it.text)
                        },
                        onSubmit = {
                            vm.submit(text.text)
                            focus.clearFocus()
                        },
                        onFocus = { focused = it; if (!it) vm.clearSuggestions() },
                        modifier = Modifier.weight(1f),
                    )
                    SortButton(s.sort, vm::setSort)
                }
            }
            Box(Modifier.weight(1f).fillMaxWidth()) {
                Body(s, vm, items.isNotEmpty(), onRetry = vm::retry) {
                    Gallery(
                        rows = s.rows,
                        items = items,
                        imageLoader = imageLoader,
                        onOpen = { focus.clearFocus(); onOpen(it) },
                        state = listState,
                        contentPadding = PaddingValues(bottom = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding() + 8.dp),
                        hearts = vm.list != ListId.Favorites,
                        modifier = Modifier.fillMaxSize().onSizeChanged { vm.width(it.width / density.density.toDouble()) },
                    )
                }
            }
        }
        if (focused && s.suggestions.isNotEmpty()) {
            Suggestions(
                s.suggestions,
                onPick = { tag ->
                    text = text.withText(completeLastToken(text.text, tag.name))
                    vm.clearSuggestions()
                },
                modifier = Modifier.offset { IntOffset(0, headerHeight) }.padding(horizontal = 12.dp),
            )
        }
    }
}

/** The gallery, or what stands in for it: loading, an error, the explanation or an empty state. */
@Composable
private fun Body(s: CollectionState, vm: CollectionViewModel, hasItems: Boolean, onRetry: () -> Unit, gallery: @Composable () -> Unit) {
    val message: String? = when {
        s.loading || s.error != null -> null
        s.explanation.isNotEmpty() -> s.explanation
        hasItems -> null
        s.searched && s.query.isNotBlank() -> "No matching images."
        vm.list is ListId.Album -> "No posts in this album."
        else -> "No favorites yet"
    }
    when {
        s.loading -> Box(Modifier.fillMaxSize(), contentAlignment = Alignment.TopCenter) {
            CircularProgressIndicator(Modifier.padding(top = 48.dp).size(28.dp), color = PbColors.textMuted, strokeWidth = 2.5.dp)
        }
        s.error != null -> Column(Modifier.fillMaxWidth().padding(top = 48.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text(s.error, color = PbColors.red, textAlign = TextAlign.Center, modifier = Modifier.padding(horizontal = 24.dp))
            OutlinedButton(onClick = onRetry, modifier = Modifier.padding(top = 8.dp)) { Text("Retry") }
        }
        message != null -> Text(
            message,
            color = PbColors.textMuted,
            textAlign = if (s.explanation.isNotEmpty()) TextAlign.Start else TextAlign.Center,
            modifier = Modifier.fillMaxWidth().padding(horizontal = 24.dp, vertical = if (s.explanation.isNotEmpty()) 12.dp else 96.dp),
        )
        else -> gallery()
    }
}

@Composable
private fun SearchField(
    value: TextFieldValue,
    onValueChange: (TextFieldValue) -> Unit,
    onSubmit: () -> Unit,
    onFocus: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
) {
    Row(
        modifier
            .height(48.dp)
            .background(PbColors.fieldBg, FieldShape)
            .border(1.dp, PbColors.fieldBorder, FieldShape),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(Modifier.weight(1f).padding(start = 14.dp), contentAlignment = Alignment.CenterStart) {
            if (value.text.isEmpty()) Text("Search tags…", color = PbColors.textFaint, fontSize = 15.sp)
            BasicTextField(
                value = value,
                onValueChange = onValueChange,
                singleLine = true,
                textStyle = MaterialTheme.typography.bodyLarge.copy(color = PbColors.text),
                cursorBrush = SolidColor(PbColors.focus),
                keyboardOptions = KeyboardOptions(
                    capitalization = KeyboardCapitalization.None,
                    autoCorrectEnabled = false,
                    imeAction = ImeAction.Search,
                ),
                keyboardActions = KeyboardActions(onSearch = { onSubmit() }),
                modifier = Modifier
                    .fillMaxWidth()
                    .testTag("collection-search")
                    .semantics { contentDescription = "Search tags" }
                    .onFocusChanged { onFocus(it.isFocused) },
            )
        }
        if (value.text.isNotEmpty()) {
            Box(
                Modifier
                    .size(48.dp)
                    .clickable(onClickLabel = "Clear search") {
                        onValueChange(TextFieldValue(""))
                    },
                contentAlignment = Alignment.Center,
            ) { Text("✕", color = PbColors.textMuted) }
        }
    }
}

/** The sort menu over [COLLECTION_SORTS], showing the applied one. */
@Composable
private fun SortButton(sort: String, onSort: (String) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        Box(
            Modifier
                .heightIn(min = 48.dp)
                .background(PbColors.buttonBg, FieldShape)
                .clickable(role = Role.Button, onClickLabel = "Sorting") { open = true }
                .padding(horizontal = 14.dp)
                .testTag("collection-sort"),
            contentAlignment = Alignment.Center,
        ) { Text("$sort ▾", color = PbColors.text, fontSize = 13.sp, modifier = Modifier.padding(vertical = 14.dp)) }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }, containerColor = PbColors.popupBg) {
            Text("Sorting", color = PbColors.textMuted, fontSize = 12.sp, modifier = Modifier.padding(horizontal = 16.dp, vertical = 8.dp))
            for (option in COLLECTION_SORTS) {
                DropdownMenuItem(
                    text = { Text(option, color = if (option == sort) PbColors.accent else PbColors.text) },
                    trailingIcon = if (option == sort) ({ Text("✓", color = PbColors.accent) }) else null,
                    onClick = {
                        open = false
                        if (option != sort) onSort(option)
                    },
                )
            }
        }
    }
}

/** Tags of the collection that complete the last term, coloured by category (most used first). */
@Composable
private fun Suggestions(tags: List<TagSuggestion>, onPick: (TagSuggestion) -> Unit, modifier: Modifier = Modifier) {
    val shape = RoundedCornerShape(16.dp)
    Column(
        modifier
            .fillMaxWidth()
            .background(PbColors.popupBg, shape)
            .border(1.dp, PbColors.popupBorder, shape)
            .padding(vertical = 4.dp),
    ) {
        for (tag in tags) {
            Row(
                Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp)
                    .clickable { onPick(tag) }
                    .padding(horizontal = 16.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(tag.name, color = categoryColor(tag.category), modifier = Modifier.weight(1f))
                Text(tag.count.toString(), color = PbColors.textFaint)
            }
        }
    }
}
