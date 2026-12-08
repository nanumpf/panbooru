package org.panbooru.app.library

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.IconButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.theme.BookmarkIcon
import org.panbooru.app.theme.MenuIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.SavedSearch
import org.panbooru.backend.source.Source
import org.panbooru.core.library.NAME_LIMIT
import org.panbooru.core.library.SAVED_SEARCH_TYPES

private val CARD_ACTIONS = listOf(SavedAction.Rename, SavedAction.ChangeType, SavedAction.EditCover, SavedAction.Delete)

/** The type filter: "" is All, else one of [SAVED_SEARCH_TYPES]. */
private val TYPE_FILTERS = listOf("") + SAVED_SEARCH_TYPES

/** What a card's menu has opened. */
private sealed interface SavedDialog {
    data class ChangeType(val search: SavedSearch) : SavedDialog
    data class Delete(val id: String) : SavedDialog
    data class Cover(val id: String) : SavedDialog
}

/**
 * The saved searches (SavedPage.qml in a two-column grid): a fan cover, the name, the type and
 * the query per card, filtered by name and type. A tap opens the search in Explore ([onOpen]); a
 * long press offers Rename, Change type, Edit cover (candidates from [source]) and Delete.
 */
@Composable
fun SavedSearchesScreen(source: Source, onOpenDrawer: () -> Unit, onOpen: (SavedSearch) -> Unit) {
    val state by LocalBackend.current.libraryState.collectAsStateWithLifecycle()
    Column(Modifier.fillMaxSize()) {
        ScreenTopBar(leading = { IconButton(onClick = onOpenDrawer) { MenuIcon() } }, title = { ScreenTitle("Saved searches") })
        when (val s = state) {
            is LibraryState.Ready -> SavedGrid(s.library, source, onOpen)
            is LibraryState.Failed -> Text(s.message, color = PbColors.red, modifier = Modifier.padding(24.dp))
            LibraryState.Opening -> Progress()
        }
    }
}

@Composable
private fun Progress() {
    Box(Modifier.fillMaxWidth().padding(top = 48.dp), contentAlignment = Alignment.Center) {
        CircularProgressIndicator(Modifier.size(28.dp), color = PbColors.textMuted, strokeWidth = 2.5.dp)
    }
}

@Composable
private fun SavedGrid(library: Library, source: Source, onOpen: (SavedSearch) -> Unit) {
    var attempt by remember { mutableIntStateOf(0) }
    val searches by rememberLibraryValue(setOf(ChangeKind.Saved), attempt) { lib -> lib.listSavedSearches("", "") }
    val toaster = LocalToaster.current
    // Outlives the dialogs: a write cancelled after it committed would never announce its change.
    val scope = rememberCoroutineScope()
    var filter by rememberSaveable { mutableStateOf("") }
    var type by rememberSaveable { mutableStateOf("") }
    var renaming by remember { mutableStateOf<String?>(null) }
    var dialog by remember { mutableStateOf<SavedDialog?>(null) }

    val read = searches
    val all = (read as? LibraryResult.Ok)?.value
    when {
        read == null -> Progress()
        read is LibraryResult.Failed -> LibraryReadError(read.message) { attempt++ }
        all.isNullOrEmpty() -> Empty("No saved searches yet", "Save an applied search using the bookmark button beside the search field.")
        else -> Column(Modifier.fillMaxSize()) {
            PickerField(
                filter,
                { filter = it },
                "Search saved searches…",
                Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 12.dp)
                    .testTag("saved-search")
                    .semantics { contentDescription = "Saved search" },
            )
            TypeFilter(type, onType = { type = it })
            val needle = filter.trim().lowercase()
            val visible = all.filter { (type.isEmpty() || it.type == type) && needle in it.name.lowercase() }
            if (visible.isEmpty()) {
                Empty("No results", null)
            } else {
                LazyVerticalGrid(
                    columns = AlbumColumns,
                    modifier = Modifier.fillMaxSize(),
                    contentPadding = PaddingValues(
                        start = 12.dp,
                        end = 12.dp,
                        top = 4.dp,
                        bottom = WindowInsets.navigationBars.asPaddingValues().calculateBottomPadding() + 16.dp,
                    ),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    items(visible, key = { it.id }) { search ->
                        SavedCard(
                            search = search,
                            renaming = renaming == search.id,
                            onOpen = { onOpen(search) },
                            onAction = { action ->
                                when (action) {
                                    SavedAction.Rename -> renaming = search.id
                                    SavedAction.ChangeType -> dialog = SavedDialog.ChangeType(search)
                                    SavedAction.EditCover -> dialog = SavedDialog.Cover(search.id)
                                    SavedAction.Delete -> dialog = SavedDialog.Delete(search.id)
                                }
                            },
                            onRename = { name ->
                                renaming = null
                                if (name != search.name) scope.launch { renameSavedSearch(library, toaster, search.id, name) }
                            },
                            onRenameCancel = { if (renaming == search.id) renaming = null },
                        )
                    }
                }
            }
        }
    }

    when (val d = dialog) {
        is SavedDialog.ChangeType -> ChangeTypeDialog(
            d.search.type,
            onSave = { t -> scope.launch { setSavedSearchType(library, toaster, d.search.id, t) } },
            onDismiss = { dialog = null },
        )
        is SavedDialog.Delete -> DeleteSavedSearchDialog(
            onConfirm = { scope.launch { deleteSavedSearch(library, toaster, d.id) } },
            onDismiss = { dialog = null },
        )
        is SavedDialog.Cover -> CoverEditor(CoverTarget.Saved(d.id), onDone = { dialog = null }, source = source)
        null -> {}
    }
}

@Composable
private fun TypeFilter(type: String, onType: (String) -> Unit) {
    Row(
        Modifier
            .fillMaxWidth()
            .horizontalScroll(rememberScrollState())
            .padding(horizontal = 12.dp, vertical = 4.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        for (t in TYPE_FILTERS) {
            val label = if (t.isEmpty()) "All" else savedTypeLabel(t)
            FilterChip(
                selected = type == t,
                onClick = { onType(t) },
                label = { Text(label) },
                colors = FilterChipDefaults.filterChipColors(
                    labelColor = PbColors.textMuted,
                    selectedContainerColor = PbColors.popupActive,
                    selectedLabelColor = PbColors.text,
                ),
                modifier = Modifier.testTag("saved-type-${t.ifEmpty { "all" }}"),
            )
        }
    }
}

@Composable
private fun Empty(title: String, hint: String?) {
    Column(
        Modifier.fillMaxWidth().padding(top = 96.dp, start = 32.dp, end = 32.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        BookmarkIcon(filled = false, color = PbColors.textFaint, size = 28.dp)
        Text(title, color = PbColors.textMuted, modifier = Modifier.padding(top = 12.dp))
        if (hint != null) {
            Text(hint, color = PbColors.textFaint, fontSize = 13.sp, textAlign = TextAlign.Center, modifier = Modifier.padding(top = 6.dp))
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun SavedCard(
    search: SavedSearch,
    renaming: Boolean,
    onOpen: () -> Unit,
    onAction: (SavedAction) -> Unit,
    onRename: (String) -> Unit,
    onRenameCancel: () -> Unit,
) {
    var menu by remember { mutableStateOf(false) }
    val type = savedTypeLabel(search.type)
    val query = search.applied.query.ifEmpty { "All posts" }
    Box {
        Column(
            Modifier
                .fillMaxWidth()
                .background(if (menu) PbColors.popupBg else PbColors.background, RoundedCornerShape(13.dp))
                .combinedClickable(
                    role = Role.Button,
                    onClickLabel = "Open",
                    onLongClickLabel = "Saved search actions",
                    onLongClick = { menu = true },
                    onClick = onOpen,
                )
                .semantics(mergeDescendants = true) { contentDescription = "${search.name}, $type" }
                .testTag("saved-card-${search.id}")
                .padding(start = 6.dp, end = 6.dp, top = 8.dp, bottom = 6.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            CoverFan(search.cover, Modifier.padding(horizontal = 6.dp), image = ::savedFaceImage)
            if (renaming) {
                Box(
                    Modifier
                        .padding(top = 8.dp)
                        .fillMaxWidth()
                        .heightIn(min = 48.dp)
                        .background(PbColors.fieldBg, RoundedCornerShape(8.dp))
                        .padding(horizontal = 8.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    InlineNameField(search.name, onRename, onRenameCancel, Modifier.fillMaxWidth(), maxLength = NAME_LIMIT, label = "Saved search name")
                }
            } else {
                Text(
                    search.name,
                    color = PbColors.text,
                    fontSize = 14.sp,
                    fontWeight = FontWeight.Medium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(top = 10.dp),
                )
            }
            Text(type, color = PbColors.textFaint, fontSize = 11.sp, modifier = Modifier.padding(top = 2.dp))
            if (query != search.name) {
                Text(
                    query,
                    color = PbColors.textMuted,
                    fontSize = 11.sp,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.padding(top = 2.dp),
                )
            }
        }
        SavedSearchMenu(CARD_ACTIONS, menu, onDismiss = { menu = false }, onAction = onAction)
    }
}
