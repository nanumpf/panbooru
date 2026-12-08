package org.panbooru.app.explore

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.advanceTimeBy
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.test.setMain
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.panbooru.app.LibraryState
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryPaths
import org.panbooru.backend.library.SaveSource
import org.panbooru.core.library.PostMetadata
import org.panbooru.store.Database
import org.panbooru.store.OpenResult
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.TestScope
import org.panbooru.backend.source.MediaType
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag

private fun post(id: Int, w: Int = 300 + id % 7 * 40, h: Int = 300) =
    Post(id.toString(), listOf("t"), w, h, "general", null, null, MediaType.Image)

private fun page(from: Int, count: Int = 20) = SourceResult.Ok(SearchPage((from until from + count).map { post(it) }, null))

class FakeSource : Source {
    /** Result per page index; missing pages are empty. */
    val pages = mutableMapOf<Int, SourceResult<SearchPage>>()
    val searches = mutableListOf<Pair<String, Int>>()
    val prefixes = mutableListOf<String>()
    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> {
        searches += tags to page
        return pages[page] ?: SourceResult.Ok(SearchPage(emptyList(), null))
    }
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> {
        prefixes += prefix
        return SourceResult.Ok(listOf(Tag(prefix + "_tag", "general", 5)))
    }
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> = SourceResult.Ok(Unit)
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override fun hasCredentials() = false
    override fun saveSourceFor(post: Post) = SaveSource.Remote(
        PostMetadata(remoteId = post.id, tags = post.tags, width = 300.0, height = 300.0, fileUrl = "https://img4.gelbooru.com/images/aa/bb/${post.id}.jpg"),
    )
}

@OptIn(ExperimentalCoroutinesApi::class)
class ExploreViewModelTest {
    private val dispatcher = StandardTestDispatcher()
    private val source = FakeSource()

    @Before fun setUp() = Dispatchers.setMain(dispatcher)
    @After fun tearDown() = Dispatchers.resetMain()

    @get:Rule val tmp = TemporaryFolder()

    private fun vm() = ExploreViewModel(source).apply { width(400.0) }

    /** Runs the dispatcher until [done], giving the store's own threads real time to answer. */
    private fun TestScope.awaitUntil(done: () -> Boolean) {
        val deadline = System.currentTimeMillis() + 5_000
        while (true) {
            advanceUntilIdle()
            if (done()) return
            check(System.currentTimeMillis() < deadline) { "timed out" }
            Thread.sleep(5)
        }
    }

    @Test
    fun favoritesMarkedAfterLookup() = runTest(dispatcher) {
        val paths = LibraryPaths(tmp.newFolder())
        val db = (Database.open(paths.database) as OpenResult.Ok).db
        try {
            val library = Library(db, paths)
            check(library.addFavorite(source.saveSourceFor(post(3))) is org.panbooru.backend.library.LibraryResult.Ok)
            source.pages[0] = page(0)
            val state = MutableStateFlow<LibraryState>(LibraryState.Opening)
            val vm = ExploreViewModel(source, state).apply { width(400.0) }
            vm.submit("")
            advanceUntilIdle()
            assertEquals(20, vm.items.value.size)
            assertTrue("no lookup before the library is open", vm.items.value.none { it.favorite })
            state.value = LibraryState.Ready(library)
            awaitUntil { vm.items.value[3].favorite }
            assertEquals(listOf("3"), vm.items.value.filter { it.favorite }.map { it.remoteId })
            // Follows the library: a favorite added elsewhere fills its heart.
            library.addFavorite(source.saveSourceFor(post(5)))
            awaitUntil { vm.items.value[5].favorite }
        } finally {
            db.close()
        }
    }

    @Test
    fun submitLoadsFirstPage() = runTest(dispatcher) {
        source.pages[0] = page(0)
        val vm = vm()
        vm.submit("cat")
        advanceUntilIdle()
        val s = vm.state.value
        assertEquals("cat", s.query)
        assertEquals(20, s.posts.size)
        assertTrue(s.rows.isNotEmpty())
        assertEquals(PageState.Idle, s.paging)
        assertEquals(listOf("cat" to 0), source.searches)
    }

    @Test
    fun loadMoreAppendsWithoutRelayingEarlierRows() = runTest(dispatcher) {
        source.pages[0] = page(0)
        source.pages[1] = page(20)
        val vm = vm()
        vm.submit("")
        advanceUntilIdle()
        val before = vm.state.value.rows
        vm.loadMore()
        advanceUntilIdle()
        val after = vm.state.value.rows
        assertEquals(40, vm.state.value.posts.size)
        assertTrue(after.size > before.size)
        // Every row but the first page's last (partial) row keeps its geometry.
        assertEquals(before.dropLast(1), after.take(before.size - 1))
        assertEquals(listOf("" to 0, "" to 1), source.searches)
    }

    @Test
    fun pageFailureKeepsLoadedPosts() = runTest(dispatcher) {
        source.pages[0] = page(0)
        source.pages[1] = SourceResult.Failure(SourceResult.Reason.RateLimited, "slow down")
        val vm = vm()
        vm.submit("")
        advanceUntilIdle()
        vm.loadMore()
        advanceUntilIdle()
        assertEquals(20, vm.state.value.posts.size)
        assertEquals(PageState.Failed, vm.state.value.paging)
        assertEquals(SourceResult.Reason.RateLimited, vm.state.value.error?.reason)
        vm.loadMore() // ignored while failed
        advanceUntilIdle()
        assertEquals(2, source.searches.size)
        source.pages[1] = page(20)
        vm.retry()
        advanceUntilIdle()
        assertEquals(40, vm.state.value.posts.size)
        assertEquals(PageState.Idle, vm.state.value.paging)
        assertNull(vm.state.value.error)
        assertEquals("" to 1, source.searches.last())
    }

    @Test
    fun emptyPageMeansEnd() = runTest(dispatcher) {
        source.pages[0] = page(0)
        val vm = vm()
        vm.submit("")
        advanceUntilIdle()
        vm.loadMore()
        advanceUntilIdle()
        assertEquals(PageState.End, vm.state.value.paging)
        vm.loadMore()
        advanceUntilIdle()
        assertEquals(2, source.searches.size)
    }

    @Test
    fun duplicatePostsAcrossPagesAreDropped() = runTest(dispatcher) {
        source.pages[0] = page(0)
        source.pages[1] = page(15) // 15..34: 5 already loaded
        val vm = vm()
        vm.submit("")
        advanceUntilIdle()
        vm.loadMore()
        advanceUntilIdle()
        assertEquals(35, vm.state.value.posts.size)
        assertEquals(35, vm.state.value.posts.map { it.id }.toSet().size)
    }

    @Test
    fun newSubmitReplacesResults() = runTest(dispatcher) {
        source.pages[0] = page(0)
        val vm = vm()
        vm.submit("a")
        advanceUntilIdle()
        source.pages[0] = page(100, 3)
        vm.submit("b")
        advanceUntilIdle()
        assertEquals(listOf("100", "101", "102"), vm.state.value.posts.map { it.id })
    }

    @Test
    fun suggestDebouncesAndCompletesLastToken() = runTest(dispatcher) {
        val vm = vm()
        vm.suggest("cat do")
        advanceTimeBy(100)
        vm.suggest("cat dog")
        advanceTimeBy(100)
        assertTrue(source.prefixes.isEmpty())
        advanceUntilIdle()
        assertEquals(listOf("dog"), source.prefixes)
        assertEquals("dog_tag", vm.state.value.suggestions.single().name)
        assertEquals("cat dog_tag ", completeLastToken("cat dog", "dog_tag"))
        assertEquals("cat -dog_tag ", completeLastToken("cat -do", "dog_tag"))
        vm.suggest("cat -")
        advanceUntilIdle()
        assertEquals(listOf("dog"), source.prefixes)
        assertTrue(vm.state.value.suggestions.isEmpty())
    }

    @Test
    fun widthChangeRelaysRows() = runTest(dispatcher) {
        source.pages[0] = page(0)
        val vm = vm()
        vm.submit("")
        advanceUntilIdle()
        val narrow = vm.state.value.rows.size
        vm.width(1200.0)
        assertTrue(vm.state.value.rows.size < narrow)
    }
}
