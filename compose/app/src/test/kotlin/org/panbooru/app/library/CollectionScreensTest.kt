package org.panbooru.app.library

import android.os.Looper
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertHeightIsAtLeast
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.CompletableDeferred
import org.panbooru.app.shell.ToastAction
import org.panbooru.app.shell.ToastHost
import androidx.compose.ui.test.SemanticsNodeInteractionsProvider
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.longClick
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performImeAction
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.performTouchInput
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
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
import org.panbooru.app.shell.ListId
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.shell.Screen
import org.panbooru.app.shell.Shell
import org.panbooru.app.shell.Toaster
import org.panbooru.app.theme.PanbooruTheme
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.READ_FAILED
import org.panbooru.backend.library.SaveSource
import org.panbooru.backend.source.Post
import org.panbooru.backend.source.SearchPage
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult
import org.panbooru.backend.source.Tag
import org.panbooru.core.library.PostMetadata
import org.panbooru.store.exec
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.Shadows.shadowOf
import org.robolectric.annotation.Config

/** Explore stays empty here: these tests are about the library screens. */
private object NoPosts : Source {
    override suspend fun search(tags: String, page: Int): SourceResult<SearchPage> = SourceResult.Ok(SearchPage(emptyList(), 0))
    override suspend fun autocomplete(prefix: String): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override suspend fun validate(userId: String, apiKey: String): SourceResult<Unit> = SourceResult.Ok(Unit)
    override suspend fun lookupTags(names: List<String>): SourceResult<List<Tag>> = SourceResult.Ok(emptyList())
    override fun hasCredentials() = false
    override fun saveSourceFor(post: Post): SaveSource? = null
}

private fun post(id: String, vararg tags: String) = SaveSource.Remote(
    PostMetadata(
        remoteId = id,
        tags = tags.toList(),
        width = 600.0,
        height = 400.0,
        // A host the destination policy refuses: media fails locally (OfflineTestApp).
        fileUrl = "https://media.invalid/images/aa/bb/$id.jpg",
        rating = "general",
    ),
)

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class CollectionScreensTest {
    @get:Rule val rule = createComposeRule()

    private val backend = (RuntimeEnvironment.getApplication() as PanbooruApp).backend
    private lateinit var library: Library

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

    private fun isDisplayed(tag: String) = runCatching { rule.onNodeWithTag(tag).assertIsDisplayed() }.isSuccess

    private fun showShell(start: Screen): AppNavigator {
        val navigator = AppNavigator()
        navigator.navigateTo(start)
        val explore = ExploreViewModel(NoPosts, backend.libraryState)
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend) { Shell(navigator, explore) }
            }
        }
        return navigator
    }

    private fun albums() = runBlocking { (library.listAlbums() as LibraryResult.Ok).value.albums }

    /** Makes the library fail to read [tables]: they are gone, as after a corrupt page or an I/O error. */
    private fun breakTables(vararg tables: String) = runBlocking {
        library.db.write { c ->
            c.exec("pragma foreign_keys = off")
            for (table in tables) c.exec("drop table $table")
        }
    }

    @Test
    fun favoritesSayTheLibraryCouldNotBeRead() {
        runBlocking { library.addFavorite(post("p0", "solo")) }
        breakTables("favorites")
        showShell(Screen.Favorites)
        await { rule.shows(READ_FAILED) }
        assertTrue(!rule.shows("No favorites yet"))
        rule.onNodeWithText("Retry").assertIsDisplayed()
    }

    @Test
    fun albumsSayTheLibraryCouldNotBeRead() {
        runBlocking { library.createAlbum("Cats") }
        breakTables("album_items", "albums")
        showShell(Screen.Albums)
        await { rule.shows(READ_FAILED) }
        assertTrue(!rule.shows("No albums yet"))
        rule.onNodeWithText("Retry").assertIsDisplayed()
    }

    @Test
    fun anAlbumSaysTheLibraryCouldNotBeRead() {
        val album = runBlocking {
            val a = (library.createAlbum("Cats") as LibraryResult.Ok).value
            library.addAlbumItem(a.id, post("p0", "cat"))
            a
        }
        breakTables("album_items")
        showShell(Screen.Album(album.id))
        await { rule.shows(READ_FAILED) }
        assertTrue(!rule.shows("No posts in this album."))
        rule.onNodeWithText("Retry").assertIsDisplayed()
    }

    @Test
    fun coverEditorThatCannotReadTheAlbumSaysSo() {
        val album = runBlocking { (library.createAlbum("Cats") as LibraryResult.Ok).value }
        breakTables("album_items", "albums")
        val toaster = Toaster()
        var done = false
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides toaster) {
                    CoverEditor(CoverTarget.Album(album.id), onDone = { done = true })
                }
            }
        }
        await { done }
        assertEquals(READ_FAILED, toaster.current?.text)
    }

    @Test
    fun favoritesListsSavedPostsAndFiltersLocally() {
        runBlocking {
            library.addFavorite(post("p0", "cat_ears", "solo"))
            library.addFavorite(post("p1", "dog", "solo"))
            library.addFavorite(post("p2", "cat_ears"))
        }
        showShell(Screen.Favorites)
        await { rule.hasTag("tile-2") }
        assertTrue(!rule.hasTag("tile-3"))

        rule.onNodeWithTag("collection-search").performTextInput("cat_ears")
        rule.onNodeWithTag("collection-search").performImeAction()
        await { rule.hasTag("tile-1") && !rule.hasTag("tile-2") }

        rule.onNodeWithTag("collection-search").performTextReplacement("sort:score")
        rule.onNodeWithTag("collection-search").performImeAction()
        await { rule.shows("Local search does not support parentheses, or, date:, sort:, user:, fav: or pool:. For either of two tags, write {a ~ b}. Posted dates only filter exploration.") }
        assertTrue(!rule.hasTag("tile-0"))
    }

    @Test
    fun albumsCreateRenamePinAndDeleteWithUndo() {
        showShell(Screen.Albums)
        await { rule.shows("No albums yet") }

        rule.onNodeWithTag("create-album").performClick()
        rule.onNodeWithTag("album-title").performTextInput("Cats")
        rule.onNodeWithText("Create").performClick()
        await { albums().map { it.name } == listOf("Cats") }
        val id = albums().single().id
        await { rule.hasTag("album-card-$id") }

        rule.onNodeWithTag("album-card-$id").performTouchInput { longClick() }
        rule.onNodeWithText("Rename").performClick()
        rule.onNodeWithTag("rename-field").performTextReplacement("Kittens")
        rule.onNodeWithTag("rename-field").performImeAction()
        await { albums().single().name == "Kittens" }
        await { rule.shows("Kittens") }

        rule.onNodeWithTag("album-card-$id").performTouchInput { longClick() }
        rule.onNodeWithText("Pin").performClick()
        await { albums().single().pinned }
        rule.onNodeWithContentDescription("Open navigation").performClick()
        await { rule.hasTag("drawer-album-$id") && isDisplayed("drawer-album-$id") }
        rule.onNodeWithTag("drawer-albums").performClick()
        await { !isDisplayed("drawer-album-$id") }

        rule.onNodeWithTag("album-card-$id").performTouchInput { longClick() }
        rule.onNodeWithText("Delete album").performClick()
        await { rule.shows("Delete this album?") }
        rule.onNodeWithText("Delete").performClick()
        await { albums().isEmpty() }
        await { rule.shows("Album deleted") }
        rule.onNodeWithText("Undo").performClick()
        await { albums().map { it.name } == listOf("Kittens") }
        await { rule.hasTag("album-card-$id") }
    }

    @Test
    fun coverEditorSavesAManualCover() {
        val album = runBlocking {
            val a = (library.createAlbum("Birds") as LibraryResult.Ok).value
            for (i in 0 until 3) library.addAlbumItem(a.id, post("b$i", "bird_$i"))
            a
        }
        val posts = runBlocking { library.albumPosts(album.id) }
        assertEquals(3, posts.size)
        val b0 = posts.single { it.remoteId == "b0" }.id
        val b1 = posts.single { it.remoteId == "b1" }.id
        var done = false
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides Toaster()) {
                    CoverEditor(CoverTarget.Album(album.id), onDone = { done = true })
                }
            }
        }
        await { rule.hasTag("cover-candidate-$b1") }
        // The candidate search filters by tag.
        rule.onNodeWithTag("cover-search").performTextInput("bird_0")
        await { rule.hasTag("cover-candidate-$b0") && !rule.hasTag("cover-candidate-$b1") }
        rule.onNodeWithTag("cover-slot-0").performClick()
        rule.onNodeWithTag("cover-candidate-$b0").performClick()
        rule.onNodeWithText("Save").performClick()
        await { done }
        val cover = albums().single().cover
        assertTrue(cover.saved)
        assertEquals(b0, cover.faces[0]?.itemId)
    }

    @Test
    fun toastUndoIsATouchTargetAndOutlivesItsHost() {
        val toaster = Toaster()
        var hosted by mutableStateOf(true)
        val gate = CompletableDeferred<Unit>()
        var ran = false
        rule.setContent { PanbooruTheme { if (hosted) ToastHost(toaster) } }
        rule.runOnUiThread { toaster.show("Album deleted", ToastAction("Undo") { gate.await(); ran = true }) }
        rule.onNodeWithText("Undo").assertHeightIsAtLeast(48.dp)
        rule.onNodeWithText("Undo").performClick()
        // The sheet that hosted the toast closes while Undo is still running.
        rule.runOnIdle { hosted = false }
        rule.waitForIdle()
        assertTrue(rule.onAllNodes(hasText("Undo")).fetchSemanticsNodes().isEmpty())
        gate.complete(Unit)
        await { ran }
    }

    @Test
    fun albumsGridHasTwoColumnsOnANarrowPhone() {
        runBlocking {
            library.createAlbum("One")
            library.createAlbum("Two")
        }
        showShell(Screen.Albums)
        val ids = albums().map { it.id }
        await { ids.all { rule.hasTag("album-card-$it") } }
        // Robolectric's default screen is 320 dp wide, the narrowest phones.
        val (a, b) = ids.map { rule.onNodeWithTag("album-card-$it").fetchSemanticsNode().boundsInRoot }
        assertEquals(a.top, b.top, 1f)
        assertTrue(a.left != b.left)
    }

    @Test
    fun infoOfAPostThatLeftTheListIsNull() {
        runBlocking { library.addFavorite(post("p0", "solo")) }
        val vm = CollectionViewModel(ListId.Favorites, backend.libraryState, NoPosts)
        try {
            await { vm.items.value.size == 1 }
            assertEquals(600, vm.infoOf(0)?.width)
            assertNull(vm.infoOf(1))
        } finally {
            rule.runOnUiThread { vm.close() }
        }
    }

    @Test
    fun coverEditorOfAMissingSavedSearchCloses() {
        val toaster = Toaster()
        var done = false
        rule.setContent {
            PanbooruTheme {
                CompositionLocalProvider(LocalBackend provides backend, LocalToaster provides toaster) {
                    CoverEditor(CoverTarget.Saved("missing"), onDone = { done = true }, source = NoPosts)
                }
            }
        }
        await { done }
        // Gone is not an error: nothing to say.
        assertNull(toaster.current)
    }

    @Test
    fun albumHeartUnfavoritesTheFavoriteItemOfTheSamePost() {
        // The same post twice in the library: favorited as one item, in the album as another.
        val (album, favorite) = runBlocking {
            val favorite = (library.addFavorite(post("p0", "fav_tags")) as LibraryResult.Ok).value.itemId
            val a = (library.createAlbum("Mixed") as LibraryResult.Ok).value
            val member = (library.addAlbumItem(a.id, post("p0", "album_tags")) as LibraryResult.Ok).value.itemId
            assertTrue(member != favorite)
            a to favorite
        }
        val vm = CollectionViewModel(ListId.Album(album.id), backend.libraryState, NoPosts)
        val toaster = Toaster()
        try {
            await { vm.items.value.singleOrNull()?.favorite == true }
            assertEquals(favorite, vm.favoriteItemOf(0))
            rule.runOnUiThread { runBlocking { toggleFavorite(library, vm, 0, toaster) } }
            assertEquals(emptyMap<String, String>(), runBlocking { library.favoriteIds(listOf("p0")) })
            await { vm.items.value.singleOrNull()?.favorite == false }
        } finally {
            rule.runOnUiThread { vm.close() }
        }
    }
}
