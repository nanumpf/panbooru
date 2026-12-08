package org.panbooru.app.shell

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** Which posts a viewer pages through. */
sealed interface ListId {
    data object Explore : ListId
    data object Favorites : ListId
    data class Album(val id: String) : ListId
}

sealed interface Screen {
    data object Explore : Screen
    data class Viewer(val index: Int, val list: ListId) : Screen
    data object Favorites : Screen
    data object Albums : Screen
    data class Album(val id: String) : Screen
    data object SavedSearches : Screen
    data object Settings : Screen
}

/** The post list [this] screen shows or pages through, if any. */
val Screen.listId: ListId?
    get() = when (this) {
        is Screen.Viewer -> list
        Screen.Favorites -> ListId.Favorites
        is Screen.Album -> ListId.Album(id)
        else -> null
    }

/**
 * The app's own back stack. Explore is always the root. A [ViewModel] so the stack survives
 * configuration changes (rotation, dark mode, font scale), like the Explore state it sits over.
 * It also owns the app's [Toaster], whose timers and Undo actions run until the activity finishes.
 */
class AppNavigator : ViewModel() {
    val toaster = Toaster(viewModelScope)

    private val _stack = MutableStateFlow<List<Screen>>(listOf(Screen.Explore))
    val stack: StateFlow<List<Screen>> = _stack.asStateFlow()

    fun push(screen: Screen) {
        _stack.value = _stack.value + screen
    }

    /** False at the root, so the system's back (to home, with its predictive preview) runs. */
    fun pop(): Boolean {
        val s = _stack.value
        if (s.size <= 1) return false
        _stack.value = s.dropLast(1)
        return true
    }

    /**
     * Opens [screen] over what is shown (a viewer on top is left first), so Back returns there.
     * Nothing happens when it is already on top.
     */
    fun open(screen: Screen) {
        val base = _stack.value.dropLastWhile { it is Screen.Viewer }.ifEmpty { listOf(Screen.Explore) }
        _stack.value = if (base.last() == screen) base else base + screen
    }

    /** Leaves [screen] wherever it is in the stack (an album that was closed or deleted). */
    fun remove(screen: Screen) {
        if (screen == Screen.Explore) return
        val i = _stack.value.indexOf(screen)
        if (i > 0) _stack.value = _stack.value.take(i)
    }

    /** A drawer destination: Explore, or Explore plus that one screen. */
    fun navigateTo(screen: Screen) {
        _stack.value = if (screen == Screen.Explore) listOf(Screen.Explore) else listOf(Screen.Explore, screen)
    }
}
