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
    toaster.show(message, undoAction(library, toaster, removal))
}

/** The Undo button for removal [removal]: puts it back and says how that went. */
private fun undoAction(library: Library, toaster: Toaster, removal: String) = ToastAction("Undo") {
    toaster.show(if (library.undoRemoval(removal) is LibraryResult.Ok) "Restored" else "Could not undo")
}

/** Renames album [id]; a refusal is a toast. True when it was renamed. */
suspend fun renameAlbum(library: Library, toaster: Toaster, id: String, name: String): Boolean =
    when (val r = library.renameAlbum(id, name)) {
        is LibraryResult.Ok -> true
        is LibraryResult.Failed -> {
            toaster.show(r.message.ifEmpty { "Album could not be renamed" })
            false
        }
    }

/** Pins album [id] first, or unpins it and keeps it open in the drawer (AlbumsPage.qml `setPinned`). */
suspend fun setAlbumPinned(library: Library, toaster: Toaster, id: String, pinned: Boolean) {
    val r = library.pinAlbum(id, pinned, null, keepOpen = !pinned)
    if (r is LibraryResult.Failed) toaster.show(r.message.ifEmpty { "Album could not be updated" })
}

/** Deletes album [id] and offers Undo for a minute. True when it was deleted. */
suspend fun deleteAlbum(library: Library, toaster: Toaster, id: String): Boolean =
    when (val r = library.deleteAlbum(id)) {
        is LibraryResult.Failed -> {
            toaster.show(r.message.ifEmpty { "Album could not be deleted" })
            false
        }
        is LibraryResult.Ok -> {
            toaster.show("Album deleted", undoAction(library, toaster, r.value))
            true
        }
    }
