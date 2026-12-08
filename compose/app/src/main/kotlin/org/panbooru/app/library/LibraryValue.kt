package org.panbooru.app.library

import androidx.compose.runtime.Composable
import androidx.compose.runtime.State
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.Library

/**
 * A value read from the library once it is open, read again whenever a change touches one of
 * [kinds]. Null until the first read (and while the library is not open).
 */
@Composable
fun <T : Any> rememberLibraryValue(kinds: Set<ChangeKind>, read: suspend (Library) -> T): State<T?> {
    val state by LocalBackend.current.libraryState.collectAsStateWithLifecycle()
    val library = (state as? LibraryState.Ready)?.library
    return produceState<T?>(null, library) {
        if (library == null) return@produceState
        // Subscribed before the first read, so a change in between is not missed.
        launch(start = CoroutineStart.UNDISPATCHED) {
            library.changes.collect { change -> if (change.kinds.any { it in kinds }) value = read(library) }
        }
        value = read(library)
    }
}
