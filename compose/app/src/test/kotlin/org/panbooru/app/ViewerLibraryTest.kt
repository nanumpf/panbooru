package org.panbooru.app

import android.os.Looper
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.isOn
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.app.explore.ExploreViewModel
import org.panbooru.app.shell.ToastHost
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.shell.Toaster
import org.panbooru.app.theme.PanbooruTheme
import org.panbooru.app.viewer.ViewerScreen
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.source.MediaType
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag
import org.panbooru.core.library.PostMetadata
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

/** One page of posts that the library can save (the URLs are never fetched here). */
private class SavableSource : Source {
    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> {
        if (page > 0) return SourceResult.Ok(SearchPage(emptyList(), null))
        val posts = (0 until 5).map { Post("p$it", listOf("tag_$it"), 600, 400, "general", 3, null, MediaType.Image) }
        return SourceResult.Ok(SearchPage(posts, 5))
    }
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> = SourceResult.Ok(Unit)
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override fun hasCredentials() = false
    override fun saveSourceFor(post: Post): SaveSource = SaveSource.Remote(
        PostMetadata(
            remoteId = post.id,
            tags = post.tags,
            width = post.width.toDouble(),
            height = post.height.toDouble(),
            // A host the destination policy refuses: media fails locally (OfflineTestApp).
            fileUrl = "https://media.invalid/images/aa/bb/${post.id}.jpg",
            rating = post.rating,
        ),
    )
}

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class ViewerLibraryTest {
    @get:Rule val rule = createComposeRule()

    private val backend = (RuntimeEnvironment.getApplication() as PanbooruApp).backend
    private lateinit var library: Library
    private val toaster = Toaster()

    @Before
    fun openLibrary() {
        await { backend.libraryState.value !is LibraryState.Opening }
        library = (backend.libraryState.value as LibraryState.Ready).library
    }

    private fun show(start: Int): ExploreViewModel {
        val vm = ExploreViewModel(SavableSource(), backend.libraryState)
        rule.runOnUiThread { vm.width(400.0); vm.submit("") }
        await { vm.items.value.size == 5 }
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides toaster) {
                    Box(Modifier.fillMaxSize()) {
                        ViewerScreen(start = start, list = vm, onClose = {}, onTag = {})
                        ToastHost(toaster, Modifier.align(Alignment.BottomCenter))
                    }
                }
            }
        }
        return vm
    }

    /**
     * Waits for [done]. Library calls answer on the store's threads and resume on the main
     * looper, which the compose rule does not run while the UI itself is idle: run it here.
     */
    private fun await(done: () -> Boolean) = rule.waitUntil(10_000) {
        shadowOf(Looper.getMainLooper()).idle()
        done()
    }

    private fun favorites(): Map<String, String> = runBlocking { library.favoriteIds(listOf("p0", "p1", "p2", "p3", "p4")) }

    @Test
    fun favoriteWritesAndFillsTheHeart() {
        val vm = show(1)
        rule.onNodeWithTag("favorite").assertIsDisplayed()
        rule.onNodeWithTag("favorite").performClick()
        await { "p1" in favorites() }
        await { vm.items.value[1].favorite }
        rule.onNodeWithTag("favorite-filled").assertIsDisplayed()
    }

    @Test
    fun unfavoriteOffersUndoThatRestores() {
        runBlocking { library.addFavorite(SavableSource().saveSourceFor(Post("p2", listOf("tag_2"), 600, 400, "general", 3, null, MediaType.Image))) }
        val vm = show(2)
        await { vm.items.value[2].favorite }
        rule.onNodeWithTag("favorite-filled").performClick()
        await { rule.onAllNodes(hasText("Removed from Favorites")).fetchSemanticsNodes().isNotEmpty() }
        assertTrue("p2" !in favorites())
        await { !vm.items.value[2].favorite }
        rule.onNodeWithText("Undo").performClick()
        await { "p2" in favorites() }
        await { vm.items.value[2].favorite }
        rule.onNodeWithTag("favorite-filled").assertIsDisplayed()
    }

    @Test
    fun albumPickerCreatesAnAlbumAndAddsThePost() {
        show(3)
        rule.onNodeWithTag("album").performClick()
        await { rule.onAllNodes(hasText("No albums yet")).fetchSemanticsNodes().isNotEmpty() }
        rule.onNodeWithText("Create album").performClick()
        rule.onNodeWithTag("album-name").performTextInput("Cats")
        rule.onNodeWithText("Create").performClick()
        await { rule.onAllNodes(hasText("Added to Cats")).fetchSemanticsNodes().isNotEmpty() }
        val albums = runBlocking { library.listAlbums().albums }
        assertEquals(listOf("Cats"), albums.map { it.name })
        val memberships = runBlocking { library.albumMemberships(null, "p3") }
        assertEquals(listOf(albums.single().id), memberships.map { it.first })
        await { rule.onAllNodes(hasTestTag("album-${albums.single().id}") and isOn()).fetchSemanticsNodes().isNotEmpty() }
    }
}
