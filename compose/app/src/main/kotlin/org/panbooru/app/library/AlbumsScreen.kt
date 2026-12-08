package org.panbooru.app.library

import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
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
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.IconButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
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
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.theme.MenuIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.app.theme.PinIcon
import org.panbooru.backend.library.Album
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult

/** AlbumsPage.qml's subtitle. */
fun countLabel(n: Int): String = when (n) {
    0 -> "Empty"
    1 -> "1 item"
    else -> "$n items"
}

/** Two columns on a phone in portrait (AlbumsPage.qml reflowed); more once each can be 160 dp wide. */
internal object AlbumColumns : GridCells {
    override fun Density.calculateCrossAxisCellSizes(availableSize: Int, spacing: Int): List<Int> {
        val count = maxOf(2, (availableSize + spacing) / (160.dp.roundToPx() + spacing))
        val cell = (availableSize - spacing * (count - 1)) / count
        val extra = (availableSize - spacing * (count - 1)) % count
        return List(count) { cell + if (it < extra) 1 else 0 }
    }
}

private val CARD_ACTIONS = listOf(AlbumAction.Rename, AlbumAction.Pin, AlbumAction.EditCover, AlbumAction.Delete)

/**
 * The albums (AlbumsPage.qml in a two-column grid): a fan cover, the name and the item count per
 * card. A tap opens the album (it joins the drawer's temporary albums); a long press offers Rename,
 * Pin or Unpin, Edit cover and Delete album.
 */
@Composable
fun AlbumsScreen(onOpenDrawer: () -> Unit, onOpenAlbum: (String) -> Unit) {
    val backend = LocalBackend.current
    val state by backend.libraryState.collectAsStateWithLifecycle()
    var creating by remember { mutableStateOf(false) }
    val toaster = LocalToaster.current
    // Outlives the dialog: a write cancelled after it committed would never announce its change.
    val scope = rememberCoroutineScope()
    Column(Modifier.fillMaxSize()) {
        ScreenTopBar(
            leading = { IconButton(onClick = onOpenDrawer) { MenuIcon() } },
            title = { ScreenTitle("Albums") },
            actions = {
                TextButton(onClick = { creating = true }, modifier = Modifier.heightIn(min = 48.dp).testTag("create-album")) {
                    Text("Create album")
                }
            },
        )
        when (val s = state) {
            is LibraryState.Ready -> AlbumGrid(s.library, onOpenAlbum, onCreate = { creating = true })
            is LibraryState.Failed -> Text(s.message, color = PbColors.red, modifier = Modifier.padding(24.dp))
            LibraryState.Opening -> Progress()
        }
    }
    val library = (state as? LibraryState.Ready)?.library
    if (creating && library != null) {
        CreateAlbumDialog(
            onCreate = { name ->
                creating = false
                scope.launch {
                    val r = library.createAlbum(name)
                    if (r is LibraryResult.Failed) toaster.show(r.message.ifEmpty { "Album could not be created" })
                }
            },
            onDismiss = { creating = false },
        )
    }
}

@Composable
private fun Progress() {
    Box(Modifier.fillMaxWidth().padding(top = 48.dp), contentAlignment = Alignment.Center) {
        CircularProgressIndicator(Modifier.size(28.dp), color = PbColors.textMuted, strokeWidth = 2.5.dp)
    }
}

@Composable
private fun AlbumGrid(library: Library, onOpenAlbum: (String) -> Unit, onCreate: () -> Unit) {
    var attempt by remember { mutableIntStateOf(0) }
    val albums by rememberLibraryValue(setOf(ChangeKind.Albums), attempt) { it.listAlbums() }
    val toaster = LocalToaster.current
    val scope = rememberCoroutineScope()
    var renaming by remember { mutableStateOf<String?>(null) }
    var deleting by remember { mutableStateOf<String?>(null) }
    var coverFor by remember { mutableStateOf<String?>(null) }

    val read = albums
    val list = (read as? LibraryResult.Ok)?.value?.albums
    when {
        read == null -> Progress()
        read is LibraryResult.Failed -> LibraryReadError(read.message) { attempt++ }
        list.isNullOrEmpty() -> Column(Modifier.fillMaxWidth().padding(top = 96.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text("No albums yet", color = PbColors.textMuted)
            Button(onClick = onCreate, modifier = Modifier.padding(top = 12.dp).heightIn(min = 48.dp)) { Text("Create album") }
        }
        else -> LazyVerticalGrid(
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
            items(list, key = { it.id }) { album ->
                AlbumCard(
                    album = album,
                    renaming = renaming == album.id,
                    onOpen = {
                        scope.launch {
                            if (library.openTemporaryAlbum(album.id) !is LibraryResult.Ok) toaster.show("Album could not be opened")
                        }
                        onOpenAlbum(album.id)
                    },
                    onAction = { action ->
                        when (action) {
                            AlbumAction.Rename -> renaming = album.id
                            AlbumAction.Pin -> scope.launch { setAlbumPinned(library, toaster, album.id, !album.pinned) }
                            AlbumAction.EditCover -> coverFor = album.id
                            AlbumAction.Delete -> deleting = album.id
                        }
                    },
                    onRename = { name ->
                        renaming = null
                        scope.launch { renameAlbum(library, toaster, album.id, name) }
                    },
                    onRenameCancel = { if (renaming == album.id) renaming = null },
                )
            }
        }
    }

    deleting?.let { id ->
        DeleteAlbumDialog(
            confirm = "Delete",
            onConfirm = { scope.launch { deleteAlbum(library, toaster, id) } },
            onDismiss = { deleting = null },
        )
    }
    coverFor?.let { id -> CoverEditor(CoverTarget.Album(id), onDone = { coverFor = null }) }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun AlbumCard(
    album: Album,
    renaming: Boolean,
    onOpen: () -> Unit,
    onAction: (AlbumAction) -> Unit,
    onRename: (String) -> Unit,
    onRenameCancel: () -> Unit,
) {
    var menu by remember { mutableStateOf(false) }
    Box {
        Column(
            Modifier
                .fillMaxWidth()
                .background(if (menu) PbColors.popupBg else PbColors.background, RoundedCornerShape(13.dp))
                .combinedClickable(
                    role = Role.Button,
                    onClickLabel = "Open",
                    onLongClickLabel = "Album actions",
                    onLongClick = { menu = true },
                    onClick = onOpen,
                )
                .semantics(mergeDescendants = true) { contentDescription = "${album.name}, ${countLabel(album.itemCount)}" }
                .testTag("album-card-${album.id}")
                .padding(start = 6.dp, end = 6.dp, top = 8.dp, bottom = 6.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            CoverFan(album.cover, Modifier.padding(horizontal = 6.dp))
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
                    InlineNameField(album.name, onRename, onRenameCancel, Modifier.fillMaxWidth())
                }
            } else {
                Row(
                    Modifier.padding(top = 10.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    if (album.pinned) PinIcon(PbColors.textMuted)
                    Text(
                        album.name,
                        color = PbColors.text,
                        fontSize = 14.sp,
                        fontWeight = FontWeight.Medium,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
            Text(
                countLabel(album.itemCount),
                color = PbColors.textFaint,
                fontSize = 11.sp,
                textAlign = TextAlign.Center,
                modifier = Modifier.padding(top = 2.dp),
            )
        }
        AlbumMenu(album, CARD_ACTIONS, menu, onDismiss = { menu = false }, onAction = onAction)
    }
}
