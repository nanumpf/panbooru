package org.panbooru.app.library

import android.os.Looper
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.test.SemanticsNodeInteractionsProvider
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.longClick
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performImeAction
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.performTouchInput
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.PanbooruApp
import org.panbooru.app.explore.ExploreViewModel
import org.panbooru.app.shell.AppNavigator
import org.panbooru.app.shell.Screen
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.shell.Shell
import org.panbooru.app.shell.Toaster
import org.panbooru.app.theme.PanbooruTheme
import org.panbooru.backend.library.CoverImages
import org.panbooru.backend.library.CoverWorker
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.READ_FAILED
import org.panbooru.backend.library.SavedSearch
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.MediaType
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag
import org.panbooru.core.library.AppliedSearch
import org.panbooru.core.library.fromQuery
import org.panbooru.store.exec
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config
import java.io.File
import java.util.Collections

/** One page of three posts per query; remembers what was searched. Media is never fetched here. */
private class RecordingSource : Source {
    val searched: MutableList<String> = Collections.synchronizedList(mutableListOf())

    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> {
        searched.add(tags)
        if (page > 0) return SourceResult.Ok(SearchPage(emptyList(), null))
        val posts = (0 until 3).map { Post("p$it", listOf("tag_$it"), 600, 400, "general", 3, null, MediaType.Image) }
        return SourceResult.Ok(SearchPage(posts, 3))
    }
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> = SourceResult.Ok(Unit)
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override fun hasCredentials() = false
}

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class SavedSearchesTest {
    @get:Rule val rule = createComposeRule()

    private val backend = (RuntimeEnvironment.getApplication() as PanbooruApp).backend
    private lateinit var library: Library
    private val source = RecordingSource()

    @Before
    fun openLibrary() {
        await { backend.libraryState.value !is LibraryState.Opening }
        library = (backend.libraryState.value as LibraryState.Ready).library
    }

    /** Waits for [done], running the main looper the library's answers resume on (see ViewerLibraryTest). */
    private fun await(done: () -> Boolean) = rule.waitUntil(10_000) {
        shadowOf(Looper.getMainLooper()).idle()
        done()
    }

    private fun SemanticsNodeInteractionsProvider.shows(text: String) = onAllNodes(hasText(text)).fetchSemanticsNodes().isNotEmpty()

    private fun SemanticsNodeInteractionsProvider.hasTag(tag: String) = onAllNodes(hasTestTag(tag)).fetchSemanticsNodes().isNotEmpty()

    private fun showShell(start: Screen): Pair<AppNavigator, ExploreViewModel> {
        val navigator = AppNavigator()
        navigator.navigateTo(start)
        val explore = ExploreViewModel(source, backend.libraryState)
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend) { Shell(navigator, explore) }
            }
        }
        return navigator to explore
    }

    private fun saved(type: String = ""): List<SavedSearch> = runBlocking { (library.listSavedSearches("", type) as LibraryResult.Ok).value }

    /** Makes the library fail to read saved searches: the table is gone, as after a corrupt page or an I/O error. */
    private fun breakSavedSearches() = runBlocking {
        library.db.write { c ->
            c.exec("pragma foreign_keys = off")
            c.exec("drop table saved_searches")
        }
    }

    @Test
    fun savedSearchesSayTheLibraryCouldNotBeRead() {
        create("cat_ears")
        breakSavedSearches()
        showShell(Screen.SavedSearches)
        await { rule.shows(READ_FAILED) }
        assertTrue(!rule.shows("No saved searches yet"))
        rule.onNodeWithText("Retry").assertExists()
    }

    @Test
    fun coverEditorThatCannotReadTheSavedSearchSaysSo() {
        val s = create("cat_ears")
        breakSavedSearches()
        val toaster = Toaster()
        var done = false
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides toaster) {
                    CoverEditor(CoverTarget.Saved(s.id), onDone = { done = true }, source = source)
                }
            }
        }
        await { done }
        assertEquals(READ_FAILED, toaster.current?.text)
        // The saved search was never read, so its query never ran.
        assertTrue(source.searched.isEmpty())
    }

    private fun create(query: String, type: String = "search", name: String? = null): SavedSearch =
        runBlocking { (library.createSavedSearch(AppliedSearch.fromQuery(query), type, name) as LibraryResult.Ok).value }

    @Test
    fun savingFromExploreFillsTheBookmark() {
        showShell(Screen.Explore)
        rule.onNodeWithTag("search").performTextInput("cat_ears")
        rule.onNodeWithTag("search").performImeAction()
        await { "cat_ears" in source.searched }
        await { rule.hasTag("bookmark") }
        rule.onNodeWithTag("bookmark").performClick()
        await { saved().map { it.applied.query } == listOf("cat_ears") }
        await { rule.hasTag("bookmark-filled") }
        await { rule.shows("Saved search") }

        // Another search is not saved: the bookmark empties again.
        rule.onNodeWithTag("search").performTextReplacement("dog")
        rule.onNodeWithTag("search").performImeAction()
        await { rule.hasTag("bookmark") && !rule.hasTag("bookmark-filled") }
    }

    @Test
    fun savingTheSameSearchTwiceDoesNotDuplicateIt() {
        val vm = ExploreViewModel(source, backend.libraryState)
        rule.runOnUiThread { vm.width(400.0); vm.submit("cat_ears") }
        await { vm.state.value.posts.size == 3 }
        val first = runBlocking { vm.saveSearch() }
        val second = runBlocking { vm.saveSearch() }
        assertEquals("Saved search", first)
        assertEquals("Saved search", second)
        val all = saved()
        assertEquals(1, all.size)
        await { vm.state.value.saved?.id == all.single().id }
    }

    @Test
    fun theBookmarkOfASavedSearchOpensItsMenu() {
        val s = create("cat_ears")
        showShell(Screen.Explore)
        rule.onNodeWithTag("search").performTextInput("cat_ears")
        rule.onNodeWithTag("search").performImeAction()
        await { rule.hasTag("bookmark-filled") }
        rule.onNodeWithTag("bookmark-filled").performClick()
        rule.onNodeWithText("Change type").performClick()
        rule.onNodeWithText("Artist").performClick()
        rule.onNodeWithText("Save").performClick()
        await { saved().single().type == "artist" }

        rule.onNodeWithTag("bookmark-filled").performClick()
        rule.onNodeWithText("Delete").performClick()
        await { rule.shows("Delete this saved search?") }
        rule.onNodeWithText("Delete").performClick()
        await { saved().isEmpty() }
        await { rule.hasTag("bookmark") && !rule.hasTag("bookmark-filled") }
        assertTrue(s.id.isNotEmpty())
    }

    @Test
    fun openingASavedSearchRunsItsQueryInExplore() {
        val s = create("cat_ears")
        val (navigator, explore) = showShell(Screen.SavedSearches)
        await { rule.hasTag("saved-card-${s.id}") }
        rule.onNodeWithTag("saved-card-${s.id}").performClick()
        await { navigator.stack.value == listOf(Screen.Explore) }
        await { explore.state.value.query == "cat_ears" && explore.state.value.posts.size == 3 }
        assertTrue("cat_ears" in source.searched)
        await { rule.hasTag("bookmark-filled") }
    }

    @Test
    fun theTypeAndNameFiltersNarrowTheList() {
        val search = create("blue_sky")
        val artist = create("some_artist", type = "artist")
        val character = create("some_character", type = "character")
        showShell(Screen.SavedSearches)
        await { listOf(search, artist, character).all { rule.hasTag("saved-card-${it.id}") } }

        rule.onNodeWithTag("saved-type-artist").performClick()
        await { rule.hasTag("saved-card-${artist.id}") && !rule.hasTag("saved-card-${search.id}") && !rule.hasTag("saved-card-${character.id}") }

        rule.onNodeWithTag("saved-type-all").performClick()
        await { listOf(search, artist, character).all { rule.hasTag("saved-card-${it.id}") } }

        rule.onNodeWithTag("saved-search").performTextInput("CHARACTER")
        await { rule.hasTag("saved-card-${character.id}") && !rule.hasTag("saved-card-${artist.id}") }

        rule.onNodeWithTag("saved-search").performTextReplacement("nothing like it")
        await { rule.shows("No results") }
    }

    @Test
    fun renameAndDeleteFromTheCard() {
        val s = create("cat_ears")
        showShell(Screen.SavedSearches)
        await { rule.hasTag("saved-card-${s.id}") }

        rule.onNodeWithTag("saved-card-${s.id}").performTouchInput { longClick() }
        rule.onNodeWithText("Rename").performClick()
        rule.onNodeWithTag("rename-field").performTextReplacement("Cats")
        rule.onNodeWithTag("rename-field").performImeAction()
        await { saved().single().name == "Cats" }
        await { rule.shows("Cats") }

        rule.onNodeWithTag("saved-card-${s.id}").performTouchInput { longClick() }
        rule.onNodeWithText("Delete").performClick()
        await { rule.shows("Delete this saved search?") }
        rule.onNodeWithText("Delete").performClick()
        await { saved().isEmpty() }
        await { !rule.hasTag("saved-card-${s.id}") }
        await { rule.shows("No saved searches yet") }
    }

    @Test
    fun coverEditorPicksFromAFreshRunOfTheQuery() {
        val s = create("cat_ears")
        var done = false
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides Toaster()) {
                    CoverEditor(CoverTarget.Saved(s.id), onDone = { done = true }, source = source)
                }
            }
        }
        // Two columns on the 320 dp screen: p2 is below the fold.
        await { rule.hasTag("cover-candidate-p1") }
        assertTrue("cat_ears" in source.searched)
        rule.onNodeWithTag("cover-candidate-p1").performClick()
        rule.onNodeWithText("Save").performClick()
        await { done }
        val cover = saved().single().cover
        assertTrue(cover.saved)
        assertEquals("p1", cover.faces[0]?.itemId)
    }

    @Test
    fun coverEditorSaysWhyTheQueryFailed() {
        val s = create("cat_ears")
        val failing = object : Source by source {
            override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> =
                SourceResult.Failure(SourceResult.Reason.Credentials, "Add your Gelbooru API key in Settings to search.")
        }
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides Toaster()) {
                    CoverEditor(CoverTarget.Saved(s.id), onDone = {}, source = failing)
                }
            }
        }
        await { rule.shows("Add your Gelbooru API key in Settings to search.") }
        assertTrue(!rule.shows("No images to choose from yet."))
    }

    @Test
    fun openingASavedSearchRefreshesItsCoverFromTheFirstPage() {
        val s = create("cat_ears")
        val asked: MutableList<String> = Collections.synchronizedList(mutableListOf())
        val images = object : CoverImages {
            override suspend fun item(itemId: String): File? = null
            override suspend fun remote(key: MediaKey): File? {
                asked.add(key.postId)
                return null
            }
        }
        val vm = ExploreViewModel(source, MutableStateFlow(LibraryState.Ready(library, CoverWorker(library, images))))
        rule.runOnUiThread { vm.width(400.0); vm.openSaved(s) }
        await { vm.state.value.query == "cat_ears" && vm.state.value.posts.size == 3 }
        // The first result is the primary; it cannot be had here, so the refresh stops there.
        await { asked.isNotEmpty() }
        assertEquals(listOf("p0"), asked.toList())

        // A plain search refreshes nothing.
        asked.clear()
        rule.runOnUiThread { vm.submit("cat_ears") }
        await { vm.state.value.posts.size == 3 }
        rule.waitForIdle()
        assertTrue(asked.isEmpty())
    }
}
