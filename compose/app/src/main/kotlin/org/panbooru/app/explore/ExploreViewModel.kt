package org.panbooru.app.explore

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.gallery.GalleryItem
import org.panbooru.app.gallery.PostInfo
import org.panbooru.app.gallery.PostList
import org.panbooru.backend.library.ChangeKind
import org.panbooru.backend.library.CoverCandidate
import org.panbooru.backend.library.CoverWorker
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryDelta
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.library.SavedSearch
import org.panbooru.backend.library.TagRef
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.MediaType
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag
import org.panbooru.core.GalleryLayout
import org.panbooru.core.GalleryPost
import org.panbooru.core.GalleryRow
import org.panbooru.core.library.AppliedSearch
import org.panbooru.core.library.fromQuery

enum class PageState { Idle, Loading, Failed, End }

data class ExploreState(
    val query: String = "",
    val posts: List<Post> = emptyList(),
    val rows: List<GalleryRow> = emptyList(),
    /** Content height of the rows, in dp. */
    val totalHeight: Double = 0.0,
    val paging: PageState = PageState.Idle,
    val error: SourceResult.Failure? = null,
    val suggestions: List<Tag> = emptyList(),
    /** Bumps on every new search, so the gallery can scroll back to the top. */
    val generation: Int = 0,
    /** The post the viewer shows (or last showed), so the gallery can keep it in view. */
    val viewedIndex: Int = -1,
    /** Remote id to library item id of the loaded posts that are favorites. */
    val favorites: Map<String, String> = emptyMap(),
    /** The saved search matching the applied query, or null when it is not saved (or not known yet). */
    val saved: SavedSearch? = null,
)

/** How Explore shows [this] in the gallery and the viewer. */
private fun Post.toItem(favorite: Boolean) = GalleryItem(
    key = id,
    remoteId = id,
    width = width,
    height = height,
    thumb = MediaKey(id, MediaKey.Variant.Preview),
    full = MediaKey(id, if (mediaType == MediaType.Image) MediaKey.Variant.Sample else MediaKey.Variant.File),
    isVideo = mediaType == MediaType.Video,
    favorite = favorite,
)

/** Remote ids per favorites lookup ([Library.favoriteIds] looks up at most 500). */
private const val LOOKUP_BATCH = 500

private val TOKEN_PREFIX = Regex("^[-~]+")

/** One tag, not negated and not a metatag (`loneTag` in exploresearch.cpp): it can be saved as an artist or character. */
private val LONE_TAG = Regex("^[^\\s:-][^\\s:]*$")

/** The last whitespace-separated token, without its `-` / `~` operators. */
internal fun lastToken(text: String): String =
    if (text.isEmpty() || text.last().isWhitespace()) "" else text.substringAfterLast(' ').replace(TOKEN_PREFIX, "")

/** Replaces the last token of [text] with [tag] (keeping its `-` / `~`), followed by a space. */
fun completeLastToken(text: String, tag: String): String {
    val head = text.substringBeforeLast(' ', "")
    val token = text.substringAfterLast(' ')
    val ops = TOKEN_PREFIX.find(token)?.value.orEmpty()
    return (if (head.isEmpty() && ' ' !in text) "" else "$head ") + ops + tag + " "
}

/**
 * Explore's search: pages of posts from [source], laid out by [GalleryLayout] (in dp). Shared by
 * the gallery and the viewer. Once [library] is open, the loaded posts that are favorites are
 * looked up, and kept current as the library changes.
 */
class ExploreViewModel(
    /** Where Explore's posts come from; the saved-search cover editor runs queries through it too. */
    val source: Source,
    private val library: StateFlow<LibraryState> = MutableStateFlow(LibraryState.Opening),
) : ViewModel(), PostList {
    private val layout = GalleryLayout()
    private val _state = MutableStateFlow(ExploreState())
    val state: StateFlow<ExploreState> = _state.asStateFlow()
    private val _items = MutableStateFlow<List<GalleryItem>>(emptyList())
    override val items: StateFlow<List<GalleryItem>> = _items.asStateFlow()

    /** Set once the library is open. */
    private var openLibrary: Library? = null
    private var covers: CoverWorker? = null
    /** The saved search being opened: its cover refreshes from the first page of results. */
    private var coverFor: String? = null
    private var savedJob: Job? = null

    private var nextPage = 0
    private var started = false
    private var pageJob: Job? = null
    private var suggestJob: Job? = null
    private val ids = HashSet<String>()

    init {
        viewModelScope.launch {
            val ready = library.first { it !is LibraryState.Opening } as? LibraryState.Ready ?: return@launch
            openLibrary = ready.library
            covers = ready.covers
            // Undispatched: subscribed before anything else can write.
            launch(start = CoroutineStart.UNDISPATCHED) { ready.library.changes.collect { change -> onLibraryChange(change.kinds, change.deltas) } }
            if (started) lookUpSaved()
            lookUpFavorites(_state.value.posts.map { it.id })
        }
    }

    /** Runs the initial (empty) search once. */
    fun ensureStarted() {
        if (!started) submit("")
    }

    fun submit(query: String) = start(query, coverFor = null)

    /** Runs [saved]'s query; once its first page arrives, that page refreshes its automatic cover. */
    fun openSaved(saved: SavedSearch) = start(saved.applied.query, coverFor = saved.id)

    private fun start(query: String, coverFor: String?) {
        started = true
        this.coverFor = coverFor
        pageJob?.cancel()
        suggestJob?.cancel()
        layout.clear()
        ids.clear()
        nextPage = 0
        val trimmed = query.trim()
        _state.update {
            ExploreState(
                query = trimmed,
                paging = PageState.Idle,
                generation = it.generation + 1,
                favorites = it.favorites,
                saved = it.saved.takeIf { _ -> it.query == trimmed },
            )
        }
        _items.value = emptyList()
        load()
        lookUpSaved()
    }

    /**
     * Saves the applied search (an artist or character when it is one such tag) and fills the
     * bookmark. Already saved (a Conflict) also fills it, with the existing entry. Returns the toast.
     */
    suspend fun saveSearch(): String {
        val library = openLibrary ?: return "Library could not be opened"
        val query = _state.value.query
        val applied = AppliedSearch.fromQuery(query)
        val type = if (LONE_TAG.matches(applied.query)) {
            when (library.cachedTagCategories(listOf(applied.query))[applied.query]) {
                "artist" -> "artist"
                "character" -> "character"
                else -> "search"
            }
        } else {
            "search"
        }
        return when (val r = library.createSavedSearch(applied, type, null)) {
            is LibraryResult.Ok -> {
                setSaved(query, r.value)
                "Saved search"
            }
            is LibraryResult.Failed -> {
                val existing = r.matchId?.takeIf { r.code == LibraryResult.Failed.Code.Conflict }
                    ?.let { library.getSavedSearch(it) as? LibraryResult.Ok }?.value
                if (existing == null) return r.message.ifEmpty { "Search could not be saved" }
                setSaved(query, existing)
                "Saved search"
            }
        }
    }

    private fun setSaved(query: String, saved: SavedSearch?) {
        if (_state.value.query == query) _state.update { it.copy(saved = saved) }
    }

    /** Asks the library whether the applied search is saved. */
    private fun lookUpSaved() {
        val library = openLibrary ?: return
        val query = _state.value.query
        savedJob?.cancel()
        savedJob = viewModelScope.launch { setSaved(query, library.matchSavedSearch(AppliedSearch.fromQuery(query))) }
    }

    override fun loadMore() {
        val s = _state.value
        if (s.paging != PageState.Idle || !started) return
        load()
    }

    fun retry() {
        if (_state.value.paging != PageState.Failed) return
        _state.update { it.copy(paging = PageState.Idle, error = null) }
        load()
    }

    fun width(dp: Double) {
        if (layout.setContainerWidth(dp)) publishRows()
    }

    fun rowHeight(dp: Int) {
        if (layout.setTargetHeight(dp.toDouble())) publishRows()
    }

    fun suggest(text: String) {
        suggestJob?.cancel()
        val prefix = lastToken(text)
        if (prefix.isEmpty()) {
            _state.update { it.copy(suggestions = emptyList()) }
            return
        }
        suggestJob = viewModelScope.launch {
            delay(150)
            val r = source.autocomplete(prefix)
            if (r is SourceResult.Ok) _state.update { it.copy(suggestions = r.value) }
        }
    }

    fun viewed(index: Int) {
        _state.update { it.copy(viewedIndex = index) }
    }

    fun clearSuggestions() {
        suggestJob?.cancel()
        _state.update { it.copy(suggestions = emptyList()) }
    }

    private fun load() {
        val query = _state.value.query
        val page = nextPage
        _state.update { it.copy(paging = PageState.Loading) }
        pageJob = viewModelScope.launch {
            when (val r = source.search(query, page)) {
                is SourceResult.Ok -> {
                    val fresh = r.value.posts.filter { ids.add(it.id) }
                    nextPage = page + 1
                    val opened = coverFor
                    if (page == 0 && opened != null && r.value.posts.isNotEmpty()) {
                        coverFor = null
                        covers?.refreshSavedSearch(opened, r.value.posts.map { CoverCandidate(it.id, MediaKey(it.id, MediaKey.Variant.Preview)) })
                    }
                    if (r.value.posts.isEmpty()) {
                        _state.update { it.copy(paging = PageState.End, error = null) }
                        return@launch
                    }
                    layout.append(fresh.map { GalleryPost(it.id, it.width.toDouble(), it.height.toDouble()) })
                    val total = r.value.total
                    val posts = _state.value.posts + fresh
                    val end = total != null && posts.size >= total
                    _state.update {
                        it.copy(
                            posts = posts,
                            rows = layout.rows,
                            totalHeight = layout.totalHeight,
                            paging = if (end) PageState.End else PageState.Idle,
                            error = null,
                        )
                    }
                    val favorites = _state.value.favorites
                    _items.value = _items.value + fresh.map { it.toItem(it.id in favorites) }
                    if (openLibrary != null) launch { lookUpFavorites(fresh.map { it.id }) }
                }
                is SourceResult.Failure -> _state.update { it.copy(paging = PageState.Failed, error = r) }
            }
        }
    }

    override fun tagsOf(index: Int): List<TagRef> =
        _state.value.posts.getOrNull(index)?.tags.orEmpty().map { TagRef(it, "unknown") }

    override fun infoOf(index: Int): PostInfo? {
        val post = _state.value.posts.getOrNull(index) ?: return null
        return PostInfo(post.width, post.height, post.rating, post.score?.toDouble(), post.postedAtMs)
    }

    override fun saveSourceOf(index: Int): SaveSource? = _state.value.posts.getOrNull(index)?.let(source::saveSourceFor)

    override fun favoriteItemOf(index: Int): String? =
        _state.value.posts.getOrNull(index)?.let { _state.value.favorites[it.id] }

    /** Asks the library which of [remoteIds] are favorites; the answer replaces what was known of them. */
    private suspend fun lookUpFavorites(remoteIds: List<String>) {
        val library = openLibrary ?: return
        for (batch in remoteIds.distinct().chunked(LOOKUP_BATCH)) {
            val found = library.favoriteIds(batch)
            setFavorites { map ->
                for (id in batch) {
                    val item = found[id]
                    if (item != null) map[id] = item else map.remove(id)
                }
            }
        }
    }

    private suspend fun onLibraryChange(kinds: Set<ChangeKind>, deltas: List<LibraryDelta>) {
        if (ChangeKind.Saved in kinds && started) lookUpSaved()
        if (ChangeKind.Favorites !in kinds) return
        val favoriteDeltas = deltas.filter { it is LibraryDelta.FavoriteAdded || it is LibraryDelta.FavoriteRemoved }
        if (favoriteDeltas.isEmpty()) {
            // A change without deltas (an undo): ask again for everything loaded.
            lookUpFavorites(_state.value.posts.map { it.id })
            return
        }
        setFavorites { map ->
            for (delta in favoriteDeltas) when (delta) {
                is LibraryDelta.FavoriteAdded -> map[delta.remoteId] = delta.itemId
                is LibraryDelta.FavoriteRemoved -> map.remove(delta.remoteId)
                else -> {}
            }
        }
    }

    /** Edits the favorites map and refreshes the hearts of the items it changed. */
    private fun setFavorites(edit: (MutableMap<String, String>) -> Unit) {
        val before = _state.value.favorites
        val after = before.toMutableMap().also(edit)
        if (after == before) return
        _state.update { it.copy(favorites = after) }
        _items.value = _items.value.map { item ->
            val favorite = item.remoteId in after
            if (item.favorite == favorite) item else item.copy(favorite = favorite)
        }
    }

    private fun publishRows() {
        _state.update { it.copy(rows = layout.rows, totalHeight = layout.totalHeight) }
    }
}
