package org.panbooru.app.library

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.Album

/** Album names are at most this long after trimming (the library checks it too). */
const val ALBUM_NAME_MAX = 80

/** The album actions of a menu (AlbumsPage.qml's context menu, CollectionView.qml's header). */
enum class AlbumAction { Rename, Pin, EditCover, Delete }

/** A long-press or ⋮ menu over [album] offering [actions]; rows are 48 dp high. */
@Composable
fun AlbumMenu(album: Album, actions: List<AlbumAction>, expanded: Boolean, onDismiss: () -> Unit, onAction: (AlbumAction) -> Unit) {
    DropdownMenu(expanded = expanded, onDismissRequest = onDismiss, containerColor = PbColors.popupBg) {
        for (action in actions) {
            val label = when (action) {
                AlbumAction.Rename -> "Rename"
                AlbumAction.Pin -> if (album.pinned) "Unpin" else "Pin"
                AlbumAction.EditCover -> "Edit cover"
                AlbumAction.Delete -> "Delete album"
            }
            DropdownMenuItem(
                text = { Text(label, color = if (action == AlbumAction.Delete) PbColors.red else PbColors.text) },
                onClick = {
                    onDismiss()
                    onAction(action)
                },
            )
        }
    }
}

/** "Create album" (AlbumsPage.qml's TextPromptDialog): [onCreate] gets the trimmed title. */
@Composable
fun CreateAlbumDialog(onCreate: (String) -> Unit, onDismiss: () -> Unit) {
    var name by remember { mutableStateOf("") }
    var message by remember { mutableStateOf("") }
    val submit = {
        val trimmed = name.trim()
        if (trimmed.isEmpty()) message = "Enter a title." else onCreate(trimmed)
    }
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = PbColors.dialogBg,
        title = { Text("Create album") },
        text = {
            Column {
                PickerField(
                    value = name,
                    onChange = { name = it.take(ALBUM_NAME_MAX); message = "" },
                    placeholder = "Album name",
                    modifier = Modifier.fillMaxWidth().testTag("album-title").semantics { contentDescription = "New album title" },
                    onDone = submit,
                )
                if (message.isNotEmpty()) Text(message, color = PbColors.red, fontSize = 12.sp, modifier = Modifier.padding(top = 6.dp))
            }
        },
        confirmButton = { TextButton(onClick = submit) { Text("Create") } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** "Delete this album?" with the desktop body; [confirm] is the button's text. */
@Composable
fun DeleteAlbumDialog(confirm: String, onConfirm: () -> Unit, onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = PbColors.dialogBg,
        title = { Text("Delete this album?") },
        text = {
            Text(
                "You can undo this for a minute. After that, posts that belong to no other album and are not favorites are removed from the library.",
                color = PbColors.textDim,
            )
        },
        confirmButton = {
            TextButton(onClick = { onDismiss(); onConfirm() }) { Text(confirm, color = PbColors.red) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/**
 * A name edited in place (CollectionCard.qml's rename field): focused with the text selected; Done
 * submits a non-blank name, leaving the field cancels. [maxLength] and [label] default to an album's.
 */
@Composable
fun InlineNameField(
    initial: String,
    onSubmit: (String) -> Unit,
    onCancel: () -> Unit,
    modifier: Modifier = Modifier,
    style: TextStyle = MaterialTheme.typography.bodyLarge,
    maxLength: Int = ALBUM_NAME_MAX,
    label: String = "Album name",
) {
    var value by remember { mutableStateOf(TextFieldValue(initial, TextRange(0, initial.length))) }
    var focused by remember { mutableStateOf(false) }
    var finished by remember { mutableStateOf(false) }
    val focus = remember { FocusRequester() }
    LaunchedEffect(Unit) { focus.requestFocus() }
    BasicTextField(
        value = value,
        onValueChange = { value = it.copy(text = it.text.take(maxLength)) },
        singleLine = true,
        textStyle = style.copy(color = PbColors.text),
        cursorBrush = SolidColor(PbColors.focus),
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(onDone = {
            val trimmed = value.text.trim()
            if (trimmed.isNotEmpty() && !finished) {
                finished = true
                onSubmit(trimmed)
            }
        }),
        modifier = modifier
            .focusRequester(focus)
            .onFocusChanged {
                if (focused && !it.isFocused && !finished) {
                    finished = true
                    onCancel()
                }
                focused = it.isFocused
            }
            .testTag("rename-field")
            .semantics { contentDescription = label },
    )
}
