package org.panbooru.app.explore

import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.performClick
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import coil3.ImageLoader
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.panbooru.app.gallery.GalleryItem
import org.panbooru.app.theme.PanbooruTheme
import org.panbooru.backend.source.MediaKey
import org.panbooru.core.GalleryLayout
import org.panbooru.core.GalleryPost
import kotlin.math.abs

@RunWith(AndroidJUnit4::class)
class GalleryTest {
    @get:Rule val rule = createComposeRule()

    private val layout = GalleryLayout().apply {
        setGeometry(400.0, 120.0)
        setPosts((0 until 12).map { GalleryPost(it.toString(), 200.0 + it * 30, 300.0) })
    }

    private val items = (0 until 12).map {
        GalleryItem(it.toString(), it.toString(), 200 + it * 30, 300, MediaKey(it.toString(), MediaKey.Variant.Preview), MediaKey(it.toString(), MediaKey.Variant.Sample), false, favorite = it == 2)
    }

    private fun show(onOpen: (Int) -> Unit = {}) {
        val loader = ImageLoader(InstrumentationRegistry.getInstrumentation().targetContext)
        rule.setContent {
            PanbooruTheme { Gallery(rows = layout.rows, items = items, imageLoader = loader, onOpen = onOpen) }
        }
    }

    @Test
    fun tapOpensViewer() {
        var opened = -1
        show { opened = it }
        rule.onNodeWithTag("tile-3").performClick()
        assertEquals(3, opened)
    }

    @Test
    fun favoritesShowTheHeart() {
        show()
        rule.onNodeWithTag("tile-heart-2", useUnmergedTree = true).assertExists()
        rule.onNodeWithTag("tile-heart-3", useUnmergedTree = true).assertDoesNotExist()
    }

    @Test
    fun rowsUseLayoutGeometry() {
        show()
        val px = rule.density.run { 1.dp.toPx() }
        for (row in layout.rows.take(3)) for (tile in row.tiles) {
            val b = rule.onNodeWithTag("tile-${tile.index}").getUnclippedBoundsInRoot()
            fun near(actual: androidx.compose.ui.unit.Dp, expected: Double) =
                assertTrue("tile ${tile.index}: $actual vs $expected", abs(actual.value - expected) * px <= 1.0)
            near(b.left, tile.x)
            near(b.top, row.y)
            near(b.right - b.left, tile.width)
            near(b.bottom - b.top, tile.height)
        }
    }

    private fun assertTrue(message: String, ok: Boolean) = org.junit.Assert.assertTrue(message, ok)
}
