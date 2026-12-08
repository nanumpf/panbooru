package org.panbooru.core

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import kotlin.math.abs
import kotlin.math.floor

/** Port of tests/tst_gallerylayout.cpp (same inputs and assertions). */
class GalleryLayoutTest {
    private fun randomPosts(count: Int, seed: Int, firstId: Int = 0): List<GalleryPost> {
        var state = seed.toUInt()
        fun next(): Double {
            state = state * 1664525u + 1013904223u
            return state.toDouble() / 4294967296.0
        }
        return (0 until count).map {
            val w = 200 + floor(next() * 3800)
            val h = 200 + floor(next() * 3800)
            GalleryPost("p${firstId + it}", w, h)
        }
    }

    private fun layoutOf(posts: List<GalleryPost>, width: Double, target: Double) =
        GalleryLayout().apply {
            setContainerWidth(width)
            setTargetHeight(target)
            setPosts(posts)
        }

    @Test
    fun rowsFollowJustifyRowsWithGaps() {
        val posts = randomPosts(120, 7)
        val layout = layoutOf(posts, 900.0, 140.0)
        val expected = justifyRows(posts.map { JustifiedItem(it.id, it.width, it.height) }, 900.0, 140.0)
        assertEquals(expected.size, layout.rows.size)
        var y = 0.0
        var index = 0
        expected.forEachIndexed { r, exp ->
            val row = layout.rows[r]
            assertEquals(y, row.y)
            assertEquals(index, row.firstIndex)
            assertEquals(exp.size, row.tiles.size)
            var x = 0.0
            row.tiles.forEachIndexed { t, tile ->
                assertEquals(exp[t].id, tile.id)
                assertEquals(exp[t].width, tile.width)
                assertEquals(exp[t].height, tile.height)
                assertEquals(x, tile.x)
                assertEquals(index, tile.index)
                x += exp[t].width + THUMBNAIL_GAP
                index++
            }
            assertEquals(exp.first().height, row.height)
            y += row.height + THUMBNAIL_GAP
        }
        assertEquals(layout.rows.last().y + layout.rows.last().height, layout.totalHeight)
    }

    @Test
    fun emptyLayout() {
        val layout = GalleryLayout()
        assertEquals(0, layout.rows.size)
        assertEquals(0.0, layout.totalHeight)
        assertEquals(-1, layout.rowAt(10.0))
        assertEquals(-1, layout.indexAt(1.0, 1.0))
        assertFalse(layout.anchorFor(0.0).valid)
        assertNull(layout.contentYForAnchor("x", 0.0))
    }

    @Test
    fun appendMatchesFullLayoutAndKeepsEarlierRows() {
        val all = randomPosts(300, 11)
        for (batch in listOf(1, 7, 40, 100)) {
            val layout = GalleryLayout().apply { setContainerWidth(1000.0); setTargetHeight(160.0) }
            var at = 0
            while (at < all.size) {
                val before = layout.rows
                val changed = layout.append(all.subList(at, minOf(at + batch, all.size)))
                assertTrue(changed <= before.size)
                for (r in 0 until changed) assertEquals(before[r], layout.rows[r])
                at += batch
            }
            assertEquals(layoutOf(all, 1000.0, 160.0).rows, layout.rows)
        }
    }

    @Test
    fun widthAndHeightChangesRelayout() {
        val posts = randomPosts(80, 3)
        val layout = layoutOf(posts, 800.0, 150.0)
        assertFalse(layout.setContainerWidth(800.0))
        assertTrue(layout.setContainerWidth(1200.0))
        assertEquals(layoutOf(posts, 1200.0, 150.0).rows, layout.rows)
        assertTrue(layout.setTargetHeight(90.0))
        assertEquals(layoutOf(posts, 1200.0, 90.0).rows, layout.rows)
    }

    @Test
    fun clampsNarrowContainers() {
        val layout = GalleryLayout()
        layout.setContainerWidth(100.0)
        assertEquals(GalleryLayout.MIN_CONTAINER_WIDTH, layout.containerWidth)
    }

    @Test
    fun rowAndIndexLookups() {
        val layout = layoutOf(randomPosts(60, 5), 700.0, 120.0)
        for (i in 0 until 60) {
            val row = layout.rowForIndex(i)
            assertTrue(row >= 0)
            val r = layout.rows[row]
            assertTrue(i >= r.firstIndex && i < r.firstIndex + r.tiles.size)
            val tile = r.tiles[i - r.firstIndex]
            assertEquals(i, layout.indexAt(tile.x + tile.width / 2, r.y + r.height / 2))
            assertEquals(i, layout.indexAt(tile.x, r.y))
        }
        assertEquals(-1, layout.rowForIndex(-1))
        assertEquals(-1, layout.rowForIndex(60))
        assertEquals(17, layout.indexOfId("p17"))
        assertEquals(-1, layout.indexOfId("missing"))
        val first = layout.rows[0]
        assertEquals(-1, layout.indexAt(10.0, first.y + first.height + THUMBNAIL_GAP / 2))
        val last = layout.rows.last()
        val lastTile = last.tiles.last()
        if (lastTile.x + lastTile.width + 5 < 700)
            assertEquals(-1, layout.indexAt(lastTile.x + lastTile.width + 5, last.y + 1))
        assertEquals(-1, layout.indexAt(10.0, layout.totalHeight + 50))
        assertEquals(0, layout.rowAt(-100.0))
    }

    @Test
    fun anchorMatchesWebClientCapture() {
        val layout = layoutOf(randomPosts(200, 9), 900.0, 150.0)
        val inset = 8.0
        for (y in listOf(0.0, 1.0, 140.0, 777.7, 2500.0)) {
            val anchor = layout.anchorFor(y)
            assertTrue(anchor.valid)
            val row = layout.rowForIndex(layout.indexOfId(anchor.id))
            val r = layout.rows[row]
            assertTrue(r.y + r.height > y + inset)
            if (row > 0) assertTrue(layout.rows[row - 1].y + layout.rows[row - 1].height <= y + inset)
            assertEquals(r.tiles.first().id, anchor.id)
            assertEquals(r.y - (y + inset), anchor.offset)
            assertEquals(y, layout.contentYForAnchor(anchor.id, anchor.offset))
        }
        assertFalse(layout.anchorFor(layout.totalHeight + 100).valid)
        assertNull(layout.contentYForAnchor("nope", 0.0))
    }

    @Test
    fun anchorSurvivesWidthAndSizeChanges() {
        val layout = layoutOf(randomPosts(400, 21), 1000.0, 180.0)
        val anchor = layout.anchorFor(3200.0)
        assertTrue(anchor.valid)
        layout.setContainerWidth(760.0)
        val afterResize = layout.contentYForAnchor(anchor.id, anchor.offset)!!
        val again = layout.anchorFor(afterResize)
        assertEquals(anchor.offset, layout.yForId(anchor.id)!! - (afterResize + GalleryLayout.DEFAULT_ANCHOR_INSET))
        assertTrue(again.valid)
        layout.setTargetHeight(110.0)
        val afterSize = layout.contentYForAnchor(anchor.id, anchor.offset)!!
        assertEquals(anchor.offset, layout.yForId(anchor.id)!! - (afterSize + GalleryLayout.DEFAULT_ANCHOR_INSET))
        val beforeAppend = layout.yForId(anchor.id)
        layout.append(randomPosts(50, 99, 400))
        assertEquals(beforeAppend, layout.yForId(anchor.id))
    }

    @Test
    fun centersRowOfPost() {
        val layout = layoutOf(randomPosts(200, 4), 900.0, 150.0)
        val viewHeight = 700.0
        val topInset = 60.0
        val y = layout.centeredContentY("p120", 0.0, viewHeight, topInset)!!
        val row = layout.rows[layout.rowForIndex(layout.indexOfId("p120"))]
        val rowCenter = row.y + row.height / 2
        assertTrue(abs(rowCenter - ((y + topInset) + (y + viewHeight)) / 2) < 1e-9)
        assertEquals(y, layout.centeredContentY("p120", y, viewHeight, topInset))
        assertNull(layout.centeredContentY("missing", 0.0, viewHeight, topInset))
    }

    @Test
    fun duplicateIdsResolveToFirst() {
        val posts = randomPosts(10, 1).let { it + it[2] }
        assertEquals(2, layoutOf(posts, 500.0, 100.0).indexOfId("p2"))
    }

    // Plan Review Focus 2: a post without a size is a square tile, never dropped, never NaN.
    @Test
    fun zeroSizedPostBecomesSquare() {
        val layout = layoutOf(listOf(GalleryPost("z", 0.0, 0.0)), 900.0, 140.0)
        assertEquals(1, layout.rows.size)
        val tile = layout.rows[0].tiles.single()
        assertEquals(tile.height, tile.width)
        layout.rows.forEach { r ->
            assertFalse(r.y.isNaN() || r.height.isNaN())
            r.tiles.forEach { assertFalse(it.x.isNaN() || it.width.isNaN() || it.height.isNaN()) }
        }
    }
}
