package org.panbooru.app.library

import org.panbooru.app.gallery.PostList
import org.panbooru.app.shell.ToastAction
import org.panbooru.app.shell.Toaster
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult

/**
 * Favorites the post at [index] of [list], or takes it out of Favorites with Undo on the toast.
 * Failures are toasts with the desktop strings. Call on the main thread (the toaster's).
 */
suspend fun toggleFavorite(library: Library, list: PostList, index: Int, toaster: Toaster) {
    val item = list.items.value.getOrNull(index) ?: return
    if (item.favorite) {
        val itemId = list.favoriteItemOf(index)
        if (itemId == null || library.removeFavorite(itemId) !is LibraryResult.Ok) {
            toaster.show("Post could not be removed")
            return
        }
        offerUndo(library, toaster, "Removed from Favorites")
        return
    }
    val source = list.saveSourceOf(index)
    if (source == null) {
        toaster.show("Post could not be saved")
        return
    }
    if (library.addFavorite(source) !is LibraryResult.Ok) toaster.show("Favorites could not be updated.")
}

/** Shows [message] with Undo for the open removal (`Library.offerUndo` of the Qt app). */
suspend fun offerUndo(library: Library, toaster: Toaster, message: String) {
    val removal = library.currentRemoval()
    if (removal == null) {
        toaster.show(message)
        return
    }
    toaster.show(
        message,
        ToastAction("Undo") {
            toaster.show(if (library.undoRemoval(removal) is LibraryResult.Ok) "Restored" else "Could not undo")
        },
    )
}
