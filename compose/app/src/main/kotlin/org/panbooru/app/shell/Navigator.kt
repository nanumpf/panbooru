package org.panbooru.app.shell

import androidx.lifecycle.ViewModel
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
    data object Settings : Screen
}

/**
 * The app's own back stack. Explore is always the root. A [ViewModel] so the stack survives
 * configuration changes (rotation, dark mode, font scale), like the Explore state it sits over.
 */
class AppNavigator : ViewModel() {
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

    /** A drawer destination: Explore, or Explore plus that one screen. */
    fun navigateTo(screen: Screen) {
        _stack.value = if (screen == Screen.Explore) listOf(Screen.Explore) else listOf(Screen.Explore, screen)
    }
}
