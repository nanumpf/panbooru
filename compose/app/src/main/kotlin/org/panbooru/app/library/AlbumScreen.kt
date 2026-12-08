package org.panbooru.app.library

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Button
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.ImageLoader
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.shell.ListId
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.theme.BackIcon
import org.panbooru.app.theme.MoreIcon
import org.panbooru.app.theme.PbColors

private val HEADER_ACTIONS = listOf(AlbumAction.Pin, AlbumAction.EditCover, AlbumAction.Delete)

/**
 * One album: [CollectionScreen] under a top bar with Back, the name (tap to rename in place) and
 * ⋮ with Pin or Unpin, Edit cover and Delete album. [onGone] leaves the screen after a delete.
 */
@Composable
fun AlbumScreen(
    vm: CollectionViewModel,
    imageLoader: ImageLoader,
    rowHeight: Int,
    onOpen: (Int) -> Unit,
    onBack: () -> Unit,
    onGone: () -> Unit,
    onBackToAlbums: () -> Unit,
) {
    val id = (vm.list as ListId.Album).id
    val s by vm.state.collectAsStateWithLifecycle()
    val state by LocalBackend.current.libraryState.collectAsStateWithLifecycle()
    val library = (state as? LibraryState.Ready)?.library
    val toaster = LocalToaster.current
    val scope = rememberCoroutineScope()
    var renaming by remember { mutableStateOf(false) }
    var menu by remember { mutableStateOf(false) }
    var deleting by remember { mutableStateOf(false) }
    /** Set once this screen deleted the album: the reload's NotFound is expected, not shown. */
    var deleted by remember { mutableStateOf(false) }
    var editingCover by remember { mutableStateOf(false) }
    val album = s.album

    if (s.notFound && !deleted) {
        Column(Modifier.fillMaxSize()) {
            ScreenTopBar(leading = { IconButton(onClick = onBack) { BackIcon() } }, title = {})
            Column(Modifier.fillMaxWidth().padding(top = 96.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Text("Album not found", color = PbColors.textMuted)
                Button(onClick = onBackToAlbums, modifier = Modifier.padding(top = 12.dp).heightIn(min = 48.dp)) { Text("Back to albums") }
            }
        }
        return
    }

    CollectionScreen(vm, imageLoader, rowHeight, onOpen) {
        ScreenTopBar(
            leading = { IconButton(onClick = onBack) { BackIcon() } },
            title = {
                val name = album?.name.orEmpty()
                if (renaming && album != null && library != null) {
                    InlineNameField(
                        initial = name,
                        onSubmit = { next ->
                            renaming = false
                            scope.launch { renameAlbum(library, toaster, id, next) }
                        },
                        onCancel = { renaming = false },
                        modifier = Modifier.fillMaxWidth(),
                        style = MaterialTheme.typography.titleLarge,
                    )
                } else {
                    ScreenTitle(
                        name,
                        Modifier
                            .heightIn(min = 48.dp)
                            .clickable(enabled = album != null, onClickLabel = "Rename") { renaming = true }
                            .padding(vertical = 12.dp),
                    )
                }
            },
            actions = {
                if (album != null) {
                    Box {
                        IconButton(onClick = { menu = true }) { MoreIcon() }
                        AlbumMenu(album, HEADER_ACTIONS, menu, onDismiss = { menu = false }) { action ->
                            when (action) {
                                AlbumAction.Pin -> library?.let { scope.launch { setAlbumPinned(it, toaster, id, !album.pinned) } }
                                AlbumAction.EditCover -> editingCover = true
                                AlbumAction.Delete -> deleting = true
                                AlbumAction.Rename -> renaming = true
                            }
                        }
                    }
                }
            },
        )
    }

    if (deleting && library != null) {
        DeleteAlbumDialog(
            confirm = "Delete album",
            onConfirm = {
                deleted = true
                scope.launch { if (deleteAlbum(library, toaster, id)) onGone() else deleted = false }
            },
            onDismiss = { deleting = false },
        )
    }
    if (editingCover) CoverEditor(CoverTarget.Album(id), onDone = { editingCover = false })
}
