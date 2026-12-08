package org.panbooru.app.library

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.RadioButton
import androidx.compose.material3.RadioButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.panbooru.app.shell.Toaster
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult
import org.panbooru.core.library.NAME_LIMIT
import org.panbooru.core.library.SAVED_SEARCH_TYPES

/** SavedPage.qml's `typeLabel`. */
fun savedTypeLabel(type: String): String = when (type) {
    "artist" -> "Artist"
    "character" -> "Character"
    else -> "Search"
}

/** The saved-search actions of a menu (SavedPage.qml's context menu, the bookmark's menu). */
enum class SavedAction { Rename, ChangeType, EditCover, Delete }

/** A long-press or bookmark menu offering [actions]; rows are 48 dp high. */
@Composable
fun SavedSearchMenu(actions: List<SavedAction>, expanded: Boolean, onDismiss: () -> Unit, onAction: (SavedAction) -> Unit) {
    DropdownMenu(expanded = expanded, onDismissRequest = onDismiss, containerColor = PbColors.popupBg) {
        for (action in actions) {
            val label = when (action) {
                SavedAction.Rename -> "Rename"
                SavedAction.ChangeType -> "Change type"
                SavedAction.EditCover -> "Edit cover"
                SavedAction.Delete -> "Delete"
            }
            DropdownMenuItem(
                text = { Text(label, color = if (action == SavedAction.Delete) PbColors.red else PbColors.text) },
                onClick = {
                    onDismiss()
                    onAction(action)
                },
            )
        }
    }
}

/** "Change type" (SavedPage.qml's type dialog) as radio rows; [onSave] gets the chosen type. */
@Composable
fun ChangeTypeDialog(current: String, onSave: (String) -> Unit, onDismiss: () -> Unit) {
    var type by remember { mutableStateOf(current) }
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = PbColors.dialogBg,
        title = { Text("Change type") },
        text = {
            Column(Modifier.selectableGroup()) {
                for (t in SAVED_SEARCH_TYPES) {
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .heightIn(min = 48.dp)
                            .selectable(selected = type == t, role = Role.RadioButton) { type = t },
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        RadioButton(selected = type == t, onClick = null, colors = RadioButtonDefaults.colors(selectedColor = PbColors.accent))
                        Text(savedTypeLabel(t), color = PbColors.text, modifier = Modifier.padding(start = 12.dp))
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = { onDismiss(); if (type != current) onSave(type) }) { Text("Save") }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** Renames a saved search where there is no card to edit in place (the bookmark's menu). */
@Composable
fun RenameSavedSearchDialog(initial: String, onRename: (String) -> Unit, onDismiss: () -> Unit) {
    var name by remember { mutableStateOf(initial) }
    var message by remember { mutableStateOf("") }
    val submit = {
        val trimmed = name.trim()
        if (trimmed.isEmpty()) {
            message = "Enter a name."
        } else {
            onDismiss()
            if (trimmed != initial) onRename(trimmed)
        }
    }
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = PbColors.dialogBg,
        title = { Text("Rename") },
        text = {
            Column {
                PickerField(
                    value = name,
                    onChange = { name = it.take(NAME_LIMIT); message = "" },
                    placeholder = "Saved search name",
                    modifier = Modifier.fillMaxWidth().testTag("saved-name").semantics { contentDescription = "Saved search name" },
                    onDone = submit,
                )
                if (message.isNotEmpty()) Text(message, color = PbColors.red, fontSize = 12.sp, modifier = Modifier.padding(top = 6.dp))
            }
        },
        confirmButton = { TextButton(onClick = submit) { Text("Rename") } },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** "Delete this saved search?" with the desktop body. */
@Composable
fun DeleteSavedSearchDialog(onConfirm: () -> Unit, onDismiss: () -> Unit) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = PbColors.dialogBg,
        title = { Text("Delete this saved search?") },
        text = { Text("Open exploration views are not affected.", color = PbColors.textDim) },
        confirmButton = {
            TextButton(onClick = { onDismiss(); onConfirm() }) { Text("Delete", color = PbColors.red) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text("Cancel") } },
    )
}

/** Renames saved search [id]; a refusal is a toast. */
suspend fun renameSavedSearch(library: Library, toaster: Toaster, id: String, name: String) {
    val r = library.updateSavedSearch(id, name, null)
    if (r is LibraryResult.Failed) toaster.show(r.message.ifEmpty { "Saved search could not be renamed" })
}

/** Changes saved search [id] to [type]; a refusal is a toast. */
suspend fun setSavedSearchType(library: Library, toaster: Toaster, id: String, type: String) {
    val r = library.updateSavedSearch(id, null, type)
    if (r is LibraryResult.Failed) toaster.show(r.message.ifEmpty { "Saved search could not be updated" })
}

/** Deletes saved search [id]; a refusal is a toast. */
suspend fun deleteSavedSearch(library: Library, toaster: Toaster, id: String) {
    val r = library.deleteSavedSearch(id)
    if (r is LibraryResult.Failed) toaster.show(r.message.ifEmpty { "Saved search could not be deleted" })
}
