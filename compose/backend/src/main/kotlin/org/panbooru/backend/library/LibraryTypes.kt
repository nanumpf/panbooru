package org.panbooru.backend.library

import org.panbooru.core.library.PostMetadata
import java.io.File
import java.util.concurrent.ConcurrentHashMap

/** Where the library lives under [root] (`context.filesDir`), laid out as on desktop. */
class LibraryPaths(val root: File) {
    val database: File = File(root, "library.sqlite")
    val originals: File = File(root, "originals")
    val coverPreviews: File = File(root, "cover-previews")

    /**
     * Preview files the cover worker has written (or is writing) before the cover row that
     * references them commits; the unreferenced-preview sweep leaves them alone. Id to hold count.
     */
    internal val previewHolds = ConcurrentHashMap<String, Int>()

    /** Test seam: runs inside the preview sweep, after it has read the referenced ids. */
    @Volatile
    internal var afterReferencedQuery: () -> Unit = {}
}

sealed interface LibraryResult<out T> {
    data class Ok<T>(val value: T) : LibraryResult<T>

    data class Failed(val code: Code, val message: String, val matchId: String? = null) : LibraryResult<Nothing> {
        enum class Code { BadRequest, NotFound, Conflict, Internal }
    }
}

enum class ChangeKind { Favorites, Items, Albums, Saved, Jobs }

sealed interface LibraryDelta {
    data class FavoriteAdded(val itemId: String, val remoteId: String) : LibraryDelta
    data class FavoriteRemoved(val itemId: String, val remoteId: String) : LibraryDelta
    data class AlbumItemAdded(val albumId: String, val itemId: String) : LibraryDelta
    data class AlbumItemRemoved(val albumId: String, val itemId: String) : LibraryDelta
}

data class LibraryChange(val kinds: Set<ChangeKind>, val deltas: List<LibraryDelta> = emptyList())

sealed interface SaveSource {
    /**
     * A post as the source handed it out. [metadata] holds upstream URLs, so only the backend
     * reads it (and [toString] leaves it out); the UI asks [remoteId].
     */
    data class Remote(internal val metadata: PostMetadata) : SaveSource {
        override fun toString() = "Remote(remoteId=${metadata.remoteId})"
    }

    /** An item already in the library, saved again from its stored snapshot. */
    data class Item(val itemId: String) : SaveSource
}

/** The source's post id of a [SaveSource.Remote], else null. */
val SaveSource.remoteId: String? get() = (this as? SaveSource.Remote)?.metadata?.remoteId

/** The library item of a [SaveSource.Item], else null. */
val SaveSource.itemId: String? get() = (this as? SaveSource.Item)?.itemId

/** [membership] is "favorite" or "album"; [original] is "queued" or "ready". */
data class SaveResult(
    val itemId: String,
    val membership: String,
    val original: String,
    /** Album saves: the membership row was new. */
    val added: Boolean = false,
)

data class TagRef(val name: String, val category: String)

enum class Availability { Ready, Queued, Unavailable }

/** `itemToJson` of the Qt app as a type. It carries no URLs: media is addressed by [id]. */
data class LibraryPost(
    val id: String,
    val remoteId: String,
    val rating: String?,
    val score: Double?,
    val fileSize: Double?,
    val postedAt: Double?,
    val addedAt: Long?,
    val tags: List<TagRef>,
    val width: Int,
    val height: Int,
    val availability: Availability,
    val isVideo: Boolean,
    val mediaType: String,
)
