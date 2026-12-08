package org.panbooru.app.gallery

/**
 * One post as a gallery or viewer shows it. [thumb] and [full] are image keys for the loader: a
 * [org.panbooru.backend.source.MediaKey] for a source post, an
 * [org.panbooru.backend.media.ItemMediaKey] for a library item. [full] is what the viewer shows
 * (a video's file for a video). [key] is unique within its list.
 */
data class GalleryItem(
    val key: String,
    val remoteId: String,
    val width: Int,
    val height: Int,
    val thumb: Any,
    val full: Any,
    val isVideo: Boolean,
    val favorite: Boolean,
)
