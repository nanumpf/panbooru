package org.panbooru.app.gallery

import kotlinx.coroutines.flow.StateFlow
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.library.TagRef

/** The facts the info sheet shows above the tags. */
data class PostInfo(
    val width: Int,
    val height: Int,
    val rating: String?,
    val score: Double?,
    val postedAtMs: Long?,
)

/** Posts a viewer pages through: Explore's search, Favorites or an album. Indices are into [items]. */
interface PostList {
    val items: StateFlow<List<GalleryItem>>

    /** Asks for the next page; ignored while one loads, after a failure or at the end. */
    fun loadMore()

    fun tagsOf(index: Int): List<TagRef>

    /** Null when [index] is no longer in the list (a collection shrank while it was shown). */
    fun infoOf(index: Int): PostInfo?

    /** What saving the post stores (opaque to the UI); null when it cannot be saved. */
    fun saveSourceOf(index: Int): SaveSource?

    /** The library item to take out of Favorites, when the post is a favorite. */
    fun favoriteItemOf(index: Int): String?
}
