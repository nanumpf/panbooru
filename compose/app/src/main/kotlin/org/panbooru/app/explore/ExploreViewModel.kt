package org.panbooru.app.explore

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag
import org.panbooru.core.GalleryLayout
import org.panbooru.core.GalleryPost
import org.panbooru.core.GalleryRow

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
)

private val TOKEN_PREFIX = Regex("^[-~]+")

/** The last whitespace-separated token, without its `-` / `~` operators. */
private fun lastToken(text: String): String =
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
 * the gallery and the viewer.
 */
class ExploreViewModel(private val source: Source) : ViewModel() {
    private val layout = GalleryLayout()
    private val _state = MutableStateFlow(ExploreState())
    val state: StateFlow<ExploreState> = _state.asStateFlow()

    private var nextPage = 0
    private var started = false
    private var pageJob: Job? = null
    private var suggestJob: Job? = null
    private val ids = HashSet<String>()

    /** Runs the initial (empty) search once. */
    fun ensureStarted() {
        if (!started) submit("")
    }

    fun submit(query: String) {
        started = true
        pageJob?.cancel()
        suggestJob?.cancel()
        layout.clear()
        ids.clear()
        nextPage = 0
        _state.update {
            ExploreState(query = query.trim(), paging = PageState.Idle, generation = it.generation + 1)
        }
        load()
    }

    fun loadMore() {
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
                }
                is SourceResult.Failure -> _state.update { it.copy(paging = PageState.Failed, error = r) }
            }
        }
    }

    private fun publishRows() {
        _state.update { it.copy(rows = layout.rows, totalHeight = layout.totalHeight) }
    }
}
