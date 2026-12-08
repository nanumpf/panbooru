package org.panbooru.app.library

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.wrapContentHeight
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CheckboxDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.shell.ToastHost
import org.panbooru.app.shell.Toaster
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.Album
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.library.itemId
import org.panbooru.backend.library.remoteId

/** Album names are at most this long (after trimming, as the library checks). */
private const val NAME_MAX = 80

/** The search field shows once there are more albums than this (AlbumPicker.qml). */
private const val SEARCH_FROM = 7

/**
 * Albums for one post, as a bottom sheet (port of AlbumPicker.qml for a single post): a list
 * that shows and toggles membership at once, a search once the list is long, and "Create album"
 * inline, which also adds the post. Adding says "Added to <album>" on a toast.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AlbumPicker(post: SaveSource, onDismiss: () -> Unit) {
    val backend = LocalBackend.current
    val state by backend.libraryState.collectAsStateWithLifecycle()
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
        containerColor = PbColors.dialogBg,
    ) {
        Column(Modifier.padding(horizontal = 16.dp).navigationBarsPadding().padding(bottom = 16.dp)) {
            Text(
                "Albums",
                color = PbColors.textMuted,
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
                modifier = Modifier.padding(start = 6.dp, bottom = 6.dp),
            )
            when (val s = state) {
                is LibraryState.Ready -> AlbumChoices(s.library, post, LocalToaster.current)
                is LibraryState.Failed -> Text(s.message, color = PbColors.red, modifier = Modifier.padding(6.dp))
                LibraryState.Opening -> CircularProgressIndicator(Modifier.padding(6.dp).size(24.dp), color = PbColors.textMuted, strokeWidth = 2.5.dp)
            }
            // The sheet covers the shell's toasts: show them here while it is open.
            ToastHost(LocalToaster.current, Modifier.align(Alignment.CenterHorizontally).padding(top = 8.dp))
        }
    }
}

@Composable
private fun AlbumChoices(library: Library, post: SaveSource, toaster: Toaster) {
    val scope = rememberCoroutineScope()
    var albums by remember { mutableStateOf<List<Album>>(emptyList()) }
    /** Album id to the item id the post has in it. */
    var members by remember { mutableStateOf<Map<String, String>>(emptyMap()) }
    var loaded by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf(false) }
    var message by remember { mutableStateOf("") }
    var filter by remember { mutableStateOf("") }
    var creating by remember { mutableStateOf(false) }
    var name by remember { mutableStateOf("") }

    val remoteId = post.remoteId
    val itemId = post.itemId

    suspend fun refresh() {
        when (val r = library.listAlbums()) {
            is LibraryResult.Ok -> albums = r.value.albums
            is LibraryResult.Failed -> message = r.message
        }
        members = library.albumMemberships(itemId, remoteId).toMap()
        loaded = true
    }

    suspend fun toggle(album: Album) {
        val member = members[album.id]
        val ok = if (member != null) {
            library.removeAlbumItem(album.id, member) is LibraryResult.Ok
        } else {
            val added = library.addAlbumItem(album.id, post) is LibraryResult.Ok
            if (added) toaster.show("Added to ${album.name}")
            added
        }
        if (!ok) message = "Album could not be updated"
        refresh()
    }

    fun act(block: suspend () -> Unit) {
        if (busy) return
        busy = true
        message = ""
        scope.launch {
            try {
                block()
            } finally {
                busy = false
            }
        }
    }

    fun create() = act {
        val trimmed = name.trim()
        if (trimmed.isEmpty()) {
            message = "Enter a title."
            return@act
        }
        when (val r = library.createAlbum(trimmed)) {
            is LibraryResult.Failed -> message = r.message.ifEmpty { "Album could not be created" }
            is LibraryResult.Ok -> {
                name = ""
                creating = false
                toggle(r.value)
            }
        }
    }

    LaunchedEffect(post) { refresh() }

    val query = filter.trim().lowercase()
    val visible = if (query.isEmpty()) albums else albums.filter { query in it.name.lowercase() }

    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
        if (albums.size > SEARCH_FROM) {
            PickerField(filter, { filter = it }, "Search albums", Modifier.fillMaxWidth().testTag("album-search"))
        }
        if (visible.isNotEmpty()) {
            LazyColumn(Modifier.fillMaxWidth().heightIn(max = 320.dp)) {
                items(visible, key = { it.id }) { album ->
                    val member = album.id in members
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .heightIn(min = 48.dp)
                            .toggleable(value = member, enabled = !busy, role = Role.Checkbox) { act { toggle(album) } }
                            .testTag("album-${album.id}")
                            .padding(horizontal = 2.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Checkbox(
                            checked = member,
                            onCheckedChange = null,
                            enabled = !busy,
                            colors = CheckboxDefaults.colors(
                                checkedColor = PbColors.primaryBg,
                                checkmarkColor = PbColors.primaryText,
                                uncheckedColor = PbColors.fieldBorder,
                            ),
                            modifier = Modifier.padding(12.dp),
                        )
                        Text(album.name, maxLines = 1, style = MaterialTheme.typography.bodyLarge)
                    }
                }
            }
        }
        if (loaded && albums.isEmpty()) {
            Text("No albums yet", color = PbColors.textFaint, modifier = Modifier.padding(6.dp))
        } else if (loaded && visible.isEmpty()) {
            Text("No results", color = PbColors.textFaint, modifier = Modifier.padding(6.dp))
        }
        HorizontalDivider(color = PbColors.separator, modifier = Modifier.padding(vertical = 4.dp))
        if (!creating) {
            Text(
                "Create album",
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 48.dp)
                    .clickable(role = Role.Button) { creating = true; message = "" }
                    .wrapContentHeight(Alignment.CenterVertically)
                    .padding(horizontal = 6.dp),
                style = MaterialTheme.typography.bodyLarge,
            )
        } else {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                PickerField(
                    value = name,
                    onChange = { name = it.take(NAME_MAX) },
                    placeholder = "Album name",
                    modifier = Modifier.weight(1f).testTag("album-name").semantics { contentDescription = "New album title" },
                    onDone = ::create,
                )
                Box(
                    Modifier
                        .heightIn(min = 48.dp)
                        .background(PbColors.primaryBg, RoundedCornerShape(10.dp))
                        .clickable(enabled = !busy, role = Role.Button, onClick = ::create)
                        .padding(horizontal = 16.dp),
                    contentAlignment = Alignment.Center,
                ) { Text("Create", color = PbColors.primaryText, fontWeight = FontWeight.SemiBold) }
            }
        }
        if (message.isNotEmpty()) {
            Text(message, color = PbColors.red, fontSize = 12.sp, modifier = Modifier.padding(horizontal = 6.dp))
        }
    }
}

@Composable
internal fun PickerField(
    value: String,
    onChange: (String) -> Unit,
    placeholder: String,
    modifier: Modifier = Modifier,
    onDone: (() -> Unit)? = null,
) {
    BasicTextField(
        value = value,
        onValueChange = onChange,
        singleLine = true,
        textStyle = MaterialTheme.typography.bodyLarge.copy(color = PbColors.text),
        cursorBrush = SolidColor(PbColors.text),
        keyboardOptions = KeyboardOptions(imeAction = if (onDone != null) ImeAction.Done else ImeAction.Search),
        keyboardActions = KeyboardActions(onAny = { onDone?.invoke() }),
        modifier = modifier,
        decorationBox = { inner ->
            Box(
                Modifier
                    .background(PbColors.fieldBg, RoundedCornerShape(10.dp))
                    .border(1.dp, PbColors.fieldBorder, RoundedCornerShape(10.dp))
                    .padding(horizontal = 12.dp, vertical = 10.dp),
            ) {
                if (value.isEmpty()) Text(placeholder, color = PbColors.textFaint, style = MaterialTheme.typography.bodyLarge)
                inner()
            }
        },
    )
}
