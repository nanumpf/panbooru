package org.panbooru.app.viewer

import androidx.activity.ComponentActivity
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotDisplayed
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeLeft
import androidx.test.espresso.Espresso
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.app.PanbooruApp
import org.panbooru.app.LocalBackend
import org.panbooru.app.explore.ExploreViewModel
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.shell.Toaster
import org.panbooru.app.theme.PanbooruTheme
import org.panbooru.backend.source.MediaType
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag

private class PagedSource : Source {
    val searches = mutableListOf<Pair<String, Int>>()
    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> {
        searches += tags to page
        if (page > 1) return SourceResult.Ok(SearchPage(emptyList(), null))
        val posts = (page * 20 until page * 20 + 20).map {
            Post(it.toString(), listOf("tag_$it", "shared"), 600, 400, "general", 3, null, MediaType.Image)
        }
        return SourceResult.Ok(SearchPage(posts, null))
    }
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> = SourceResult.Ok(Unit)
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override fun hasCredentials() = false
}

@RunWith(AndroidJUnit4::class)
class ViewerTest {
    @get:Rule val rule = createAndroidComposeRule<ComponentActivity>()
    private val source = PagedSource()
    private var closed = 0

    private fun show(start: Int): ExploreViewModel {
        val backend = (rule.activity.application as PanbooruApp).backend
        val vm = ExploreViewModel(source, backend.libraryState)
        rule.runOnUiThread { vm.width(400.0); vm.submit("") }
        rule.waitUntil(5_000) { vm.state.value.posts.size == 20 }
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides Toaster()) {
                    ViewerScreen(
                        start = start,
                        list = vm,
                        onClose = { closed++ },
                        onTag = { vm.submit(it); closed++ },
                    )
                }
            }
        }
        return vm
    }

    @Test
    fun swipeMovesToNextPost() {
        show(0)
        rule.onNodeWithTag("page-0").assertIsDisplayed()
        rule.onNodeWithTag("viewer").performTouchInput { swipeLeft() }
        rule.waitForIdle()
        rule.onNodeWithTag("page-1").assertIsDisplayed()
        rule.onNodeWithTag("page-0").assertIsNotDisplayed()
    }

    @Test
    fun nearEndLoadsMore() {
        val vm = show(17)
        rule.waitUntil(5_000) { vm.state.value.posts.size == 40 }
        assertEquals("" to 1, source.searches.last())
    }

    @Test
    fun tagTapSearchesTag() {
        val vm = show(2)
        rule.onNodeWithTag("info").performClick()
        rule.onNodeWithText("tag_2").performClick()
        rule.waitUntil(5_000) { vm.state.value.query == "tag_2" }
        assertEquals(1, closed)
    }

    @Test
    fun backClosesViewer() {
        show(0)
        Espresso.pressBack()
        rule.waitForIdle()
        assertTrue(closed == 1)
    }
}
