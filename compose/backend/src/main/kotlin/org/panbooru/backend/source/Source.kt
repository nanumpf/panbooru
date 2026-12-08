package org.panbooru.backend.source

import org.panbooru.backend.library.SaveSource

/** What the UI may call on a post source. [GelbooruClient] is the real one; tests use fakes. */
interface Source {
    suspend fun search(tags: String, page: Int): SourceResult<SearchPage>
    suspend fun autocomplete(prefix: String): SourceResult<List<Tag>>
    /** Probes the pair and stores it (and the validated flag) only when Gelbooru accepts it. */
    suspend fun validate(userId: String, apiKey: String): SourceResult<Unit>
    /** Tag categories of [names] from upstream (duplicates and empty names dropped). */
    suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>>
    /** A complete user id and API key pair is stored. Reads the keychain: call off the main thread. */
    fun hasCredentials(): Boolean
    /**
     * What the library saves for [post], opaque to the UI (it carries the upstream URLs); null when
     * the source no longer knows the post's media.
     */
    fun saveSourceFor(post: Post): SaveSource? = null
}

data class SearchPage(val posts: List<Post>, val total: Long?)

sealed interface SourceResult<out T> {
    data class Ok<T>(val value: T) : SourceResult<T>

    /** [message] is the user-facing text from src/backend/source/sourceservice.cpp. */
    data class Failure(val reason: Reason, val message: String) : SourceResult<Nothing>

    /** Mirrors UpstreamResult::Reason. */
    enum class Reason { Auth, Invalid, RateLimited, Unavailable, Credentials }
}
