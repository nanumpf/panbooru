package org.panbooru.backend.source

/**
 * Names one media file of a post without its upstream URL. The UI and the image loader pass keys;
 * only [GelbooruClient.mediaUrl] turns a key into a URL.
 */
data class MediaKey(val postId: String, val variant: Variant) {
    enum class Variant { Preview, Sample, File }
}
