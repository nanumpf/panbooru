package org.panbooru.app.library

import androidx.lifecycle.ViewModel
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.explore.lastToken
import org.panbooru.app.gallery.GalleryItem
import org.panbooru.app.gallery.PostInfo
import org.panbooru.app.gallery.PostList
import org.panbooru.app.shell.ListId
import org.panbooru.backend.library.Album
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.CollectionPage
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryPost
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.library.TagRef
import org.panbooru.backend.library.TagSuggestion
import org.panbooru.backend.library.refreshSavedTags
import org.panbooru.backend.media.ItemMediaKey
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.Source
import org.panbooru.core.GalleryLayout
import org.panbooru.core.GalleryPost
import org.panbooru.core.GalleryRow
import org.panbooru.core.library.collectionSort

data class CollectionState(
    val query: String = "",
    val sort: String = "Date added",
    val posts: List<LibraryPost> = emptyList(),
    val rows: List<GalleryRow> = emptyList(),
    /** Content height of the rows, in dp. */
    val totalHeight: Double = 0.0,
    val loading: Boolean = true,
    val error: String? = null,
    /** Why the query cannot run locally; shown instead of results. */
    val explanation: String = "",
    val searched: Boolean = false,
    /** The album (album lists only), as of the last load. */
    val album: Album? = null,
    val notFound: Boolean = false,
    val suggestions: List<TagSuggestion> = emptyList(),
    /** Bumps on every new search, so the gallery can scroll back to the top. */
    val generation: Int = 0,
    val viewedIndex: Int = -1,
)

/** Size of a post without stored dimensions (`CollectionData.toPost`). */
private const val UNKNOWN_SIZE = 190

/** Suggestions need this many characters of the last term (CollectionView.qml). */
private const val SUGGEST_FROM = 2

private const val SUGGEST_MAX = 8

private const val LOOKUP_BATCH = 500

/**
 * Favorites or one album ([list]): the whole collection for the applied query and sort, laid out
 * by [GalleryLayout], reloaded whenever the library changes what it shows. Shared by the
 * collection screen and its viewer. Every post is shown, queued ones included: M2 runs no
 * downloads, and a queued post's media is fetched through the library like any other.
 *
 * Not an androidx [ViewModel]: [CollectionModels] keeps one per list while the back stack refers
 * to it and [close]s it when it leaves.
 */
class CollectionViewModel(
    val list: ListId,
    private val libraryState: StateFlow<LibraryState>,
    private val source: Source,
) : PostList {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private val layout = GalleryLayout()
    private val _state = MutableStateFlow(CollectionState())
    val state: StateFlow<CollectionState> = _state.asStateFlow()
    private val _items = MutableStateFlow<List<GalleryItem>>(emptyList())
    override val items: StateFlow<List<GalleryItem>> = _items.asStateFlow()

    private var library: Library? = null
    /** Album lists: remote id to the item id of its favorite (which may be another item than the album's). */
    private var favoriteItems: Map<String, String> = emptyMap()
    private var loadJob: Job? = null
    private var suggestJob: Job? = null

    /** The changes that can alter what this list shows (an album's hearts follow Favorites). */
    private val watched: Set<ChangeKind> = if (list == ListId.Favorites) {
        setOf(ChangeKind.Favorites, ChangeKind.Items)
    } else {
        setOf(ChangeKind.Albums, ChangeKind.Items, ChangeKind.Favorites)
    }

    init {
        require(list != ListId.Explore) { "Explore is not a collection" }
        scope.launch {
            val ready = libraryState.first { it !is LibraryState.Opening }
            if (ready !is LibraryState.Ready) {
                _state.update { it.copy(loading = false, error = (ready as LibraryState.Failed).message) }
                return@launch
            }
            library = ready.library
            launch(start = CoroutineStart.UNDISPATCHED) {
                ready.library.changes.collect { change -> if (change.kinds.any { it in watched }) load() }
            }
            // As desktop does on each page load: refresh stale tag categories in the background.
            refreshSavedTags(ready.library, source)
            load()
        }
    }

    fun submit(query: String) {
        _state.update { it.copy(query = query.trim(), generation = it.generation + 1, suggestions = emptyList()) }
        suggestJob?.cancel()
        load()
    }

    fun setSort(sort: String) {
        _state.update { it.copy(sort = collectionSort(sort), generation = it.generation + 1) }
        load()
    }

    fun retry() = load()

    fun width(dp: Double) {
        if (layout.setContainerWidth(dp)) publishRows()
    }

    fun rowHeight(dp: Int) {
        if (layout.setTargetHeight(dp.toDouble())) publishRows()
    }

    fun viewed(index: Int) {
        _state.update { it.copy(viewedIndex = index) }
    }

    /** Local tag suggestions for the last term of [text], best first. */
    fun suggest(text: String) {
        suggestJob?.cancel()
        val term = lastToken(text)
        val library = library
        if (term.length < SUGGEST_FROM || library == null) {
            clearSuggestions()
            return
        }
        suggestJob = scope.launch {
            delay(120)
            val found = when (list) {
                is ListId.Album -> library.albumSuggestions(list.id, term)
                else -> library.favoriteSuggestions(term)
            }
            _state.update { it.copy(suggestions = found.take(SUGGEST_MAX)) }
        }
    }

    fun clearSuggestions() {
        suggestJob?.cancel()
        _state.update { it.copy(suggestions = emptyList()) }
    }

    /** Collections load whole: there is never another page. */
    override fun loadMore() {}

    override fun tagsOf(index: Int): List<TagRef> = _state.value.posts.getOrNull(index)?.tags.orEmpty()

    override fun infoOf(index: Int): PostInfo? {
        val post = _state.value.posts.getOrNull(index) ?: return null
        return PostInfo(post.width, post.height, post.rating, post.score, post.postedAt?.toLong())
    }

    override fun saveSourceOf(index: Int): SaveSource? = _state.value.posts.getOrNull(index)?.let { SaveSource.Item(it.id) }

    /** The heart follows the post's remote id, so in an album the favorite is looked up the same way (as Explore does). */
    override fun favoriteItemOf(index: Int): String? {
        if (_items.value.getOrNull(index)?.favorite != true) return null
        val post = _state.value.posts.getOrNull(index) ?: return null
        return if (list == ListId.Favorites) post.id else favoriteItems[post.remoteId]
    }

    /** Stops loading and listening; the model is not used after this. */
    fun close() {
        scope.cancel()
    }

    private fun load() {
        val library = library ?: return
        loadJob?.cancel()
        val query = _state.value.query
        val sort = _state.value.sort
        _state.update { it.copy(loading = it.posts.isEmpty()) }
        loadJob = scope.launch {
            var album: Album? = null
            val page: CollectionPage = when (list) {
                is ListId.Album -> when (val r = library.albumPage(list.id, query, sort)) {
                    is LibraryResult.Ok -> r.value.page.also { album = r.value.album }
                    is LibraryResult.Failed -> {
                        val missing = r.code == LibraryResult.Failed.Code.NotFound
                        _state.update { it.copy(loading = false, notFound = missing, error = if (missing) null else r.message) }
                        return@launch
                    }
                }
                else -> when (val r = library.favoritesPage(query, sort)) {
                    is LibraryResult.Ok -> r.value
                    is LibraryResult.Failed -> {
                        _state.update { it.copy(loading = false, error = r.message) }
                        return@launch
                    }
                }
            }
            val favoriteMap: Map<String, String> = if (list == ListId.Favorites) {
                page.posts.associate { it.remoteId to it.id }
            } else {
                page.posts.map { it.remoteId }.distinct().chunked(LOOKUP_BATCH).fold(HashMap()) { map, ids -> map.apply { putAll(library.favoriteIds(ids)) } }
            }
            layout.clear()
            layout.append(page.posts.map { GalleryPost(it.id, it.shownWidth().toDouble(), it.shownHeight().toDouble()) })
            _state.update {
                it.copy(
                    posts = page.posts,
                    rows = layout.rows,
                    totalHeight = layout.totalHeight,
                    loading = false,
                    error = null,
                    explanation = page.explanation,
                    searched = page.searched,
                    album = album ?: it.album,
                    notFound = false,
                )
            }
            favoriteItems = favoriteMap
            _items.value = page.posts.map { it.toItem(it.remoteId in favoriteMap) }
        }
    }

    private fun publishRows() {
        _state.update { it.copy(rows = layout.rows, totalHeight = layout.totalHeight) }
    }
}

private fun LibraryPost.shownWidth() = if (width > 0) width else UNKNOWN_SIZE

private fun LibraryPost.shownHeight() = if (height > 0) height else UNKNOWN_SIZE

/** How a collection shows [this] in the gallery and the viewer: media through the library. */
private fun LibraryPost.toItem(favorite: Boolean) = GalleryItem(
    key = id,
    remoteId = remoteId,
    width = shownWidth(),
    height = shownHeight(),
    thumb = ItemMediaKey(id, MediaKey.Variant.Preview),
    full = ItemMediaKey(id, if (isVideo) MediaKey.Variant.File else MediaKey.Variant.Sample),
    isVideo = isVideo,
    favorite = favorite,
)

/**
 * The collection models of the back stack, one per [ListId], so a collection screen and its
 * viewer share one and it survives recreation. [retain] closes those the stack no longer names.
 */
class CollectionModels(private val create: (ListId) -> CollectionViewModel) : ViewModel() {
    private val models = HashMap<ListId, CollectionViewModel>()

    fun get(list: ListId): CollectionViewModel = models.getOrPut(list) { create(list) }

    fun retain(lists: Set<ListId>) {
        val gone = models.keys - lists
        for (list in gone) models.remove(list)?.close()
    }

    override fun onCleared() {
        models.values.forEach { it.close() }
        models.clear()
    }
}
