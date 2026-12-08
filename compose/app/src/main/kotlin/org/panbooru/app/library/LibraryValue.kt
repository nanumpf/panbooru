package org.panbooru.app.library

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.Library

/**
 * A value read from the library once it is open, read again whenever a change touches one of
 * [kinds] or [attempt] changes (a Retry). Null until the first read (and while the library is not open).
 */
@Composable
fun <T : Any> rememberLibraryValue(kinds: Set<ChangeKind>, attempt: Int = 0, read: suspend (Library) -> T): State<T?> {
    val state by LocalBackend.current.libraryState.collectAsStateWithLifecycle()
    val library = (state as? LibraryState.Ready)?.library
    return produceState<T?>(null, library, attempt) {
        if (library == null) return@produceState
        // Subscribed before the first read, so a change in between is not missed.
        launch(start = CoroutineStart.UNDISPATCHED) {
            library.changes.collect { change -> if (change.kinds.any { it in kinds }) value = read(library) }
        }
        value = read(library)
    }
}

/**
 * Stands in for a list the library could not read (CollectionScreen's error): [message] and a
 * Retry, never the list's empty state, which would look like the library is gone.
 */
@Composable
fun LibraryReadError(message: String, onRetry: () -> Unit) {
    Column(Modifier.fillMaxWidth().padding(top = 48.dp).testTag("library-read-error"), horizontalAlignment = Alignment.CenterHorizontally) {
        Text(message, color = PbColors.red, textAlign = TextAlign.Center, modifier = Modifier.padding(horizontal = 24.dp))
        OutlinedButton(onClick = onRetry, modifier = Modifier.padding(top = 8.dp)) { Text("Retry") }
    }
}
