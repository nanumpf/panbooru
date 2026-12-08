package org.panbooru.core

import kotlin.math.max

data class GalleryPost(val id: String, val width: Double, val height: Double)

data class GalleryTile(val index: Int, val id: String, val x: Double, val width: Double, val height: Double)

data class GalleryRow(val y: Double, val height: Double, val firstIndex: Int, val tiles: List<GalleryTile>)

/**
 * Scroll anchor: the first tile whose bottom is below the anchor line, and where its top sits
 * relative to that line. Invalid (empty id) when the layout is empty or scrolled past the end.
 */
data class GalleryAnchor(val id: String = "", val offset: Double = 0.0) {
    val valid: Boolean get() = id.isNotEmpty()
}

/**
 * Port of `GalleryLayout` (src/core/galleryLayout.cpp): justified rows top to bottom with
 * [THUMBNAIL_GAP] between rows and tiles. Appending at an unchanged width re-justifies only from
 * the last row, so earlier rows keep their exact geometry. [rows] is an immutable snapshot.
 *
 * Unlike the C++ layout, a post without a usable size (width or height <= 0) is laid out as a
 * square (the C++ one gives it zero width); posts with sizes match it exactly.
 */
class GalleryLayout {
    var containerWidth = MIN_CONTAINER_WIDTH
        private set
    var targetHeight = 190.0
        private set
    var posts: List<GalleryPost> = emptyList()
        private set
    var rows: List<GalleryRow> = emptyList()
        private set
    private val indexById = HashMap<String, Int>()

    /** Content height: last row bottom, 0 when empty. */
    val totalHeight: Double get() = rows.lastOrNull()?.let { it.y + it.height } ?: 0.0

    /** Returns true when the layout changed (all rows are recomputed). */
    fun setContainerWidth(width: Double): Boolean {
        val w = max(width, MIN_CONTAINER_WIDTH)
        if (w == containerWidth) return false
        containerWidth = w
        relayoutFrom(0, 0)
        return true
    }

    fun setTargetHeight(height: Double): Boolean {
        if (height == targetHeight) return false
        targetHeight = height
        relayoutFrom(0, 0)
        return true
    }

    /** Both at once; true when either changed. */
    fun setGeometry(width: Double, height: Double): Boolean {
        val w = max(width, MIN_CONTAINER_WIDTH)
        if (w == containerWidth && height == targetHeight) return false
        containerWidth = w
        targetHeight = height
        relayoutFrom(0, 0)
        return true
    }

    fun setPosts(newPosts: List<GalleryPost>) {
        posts = newPosts.toList()
        indexById.clear()
        posts.forEachIndexed { i, p -> indexById.putIfAbsent(p.id, i) } // first occurrence wins
        relayoutFrom(0, 0)
    }

    /**
     * Appends posts. Returns the index of the first row that changed (rows before it are
     * untouched); equals the row count before the call when only new rows were added.
     */
    fun append(more: List<GalleryPost>): Int {
        if (more.isEmpty()) return rows.size
        val firstNew = posts.size
        posts = posts + more
        for (i in firstNew until posts.size) indexById.putIfAbsent(posts[i].id, i)
        if (rows.isEmpty()) {
            relayoutFrom(0, 0)
            return 0
        }
        val tail = rows.size - 1
        relayoutFrom(rows[tail].firstIndex, tail)
        return tail
    }

    fun clear() {
        posts = emptyList()
        rows = emptyList()
        indexById.clear()
    }

    private fun relayoutFrom(firstIndex: Int, firstRow: Int) {
        val items = (firstIndex until posts.size).map { i ->
            val p = posts[i]
            if (p.width > 0 && p.height > 0) JustifiedItem(p.id, p.width, p.height)
            else JustifiedItem(p.id, 1.0, 1.0)
        }
        val justified = justifyRows(items, containerWidth, targetHeight)
        val out = ArrayList<GalleryRow>(firstRow + justified.size)
        out.addAll(rows.subList(0, firstRow))
        var y = out.lastOrNull()?.let { it.y + it.height + THUMBNAIL_GAP } ?: 0.0
        var index = firstIndex
        for (row in justified) {
            var x = 0.0
            val tiles = row.map { item ->
                GalleryTile(index++, item.id, x, item.width, item.height).also { x += item.width + THUMBNAIL_GAP }
            }
            val height = row.firstOrNull()?.height ?: 0.0
            out += GalleryRow(y, height, tiles.first().index, tiles)
            y += height + THUMBNAIL_GAP
        }
        rows = out
    }

    /** Row holding post [index], or -1. */
    fun rowForIndex(index: Int): Int {
        if (index < 0 || index >= posts.size || rows.isEmpty()) return -1
        return upperBound { index < it.firstIndex } - 1
    }

    /** Row whose extent contains [y] (the gap below belongs to it), clamped; -1 when empty. */
    fun rowAt(y: Double): Int {
        if (rows.isEmpty()) return -1
        return max(0, upperBound { y < it.y } - 1)
    }

    /** Post index under ([x], [y]) or -1 (gaps and the area right of a short row miss). */
    fun indexAt(x: Double, y: Double): Int {
        val r = rowAt(y)
        if (r < 0) return -1
        val row = rows[r]
        if (y < row.y || y > row.y + row.height) return -1
        return row.tiles.firstOrNull { x >= it.x && x <= it.x + it.width }?.index ?: -1
    }

    fun indexOfId(id: String): Int = indexById[id] ?: -1

    fun yForId(id: String): Double? = rowForIndex(indexOfId(id)).takeIf { it >= 0 }?.let { rows[it].y }

    fun anchorFor(contentY: Double, inset: Double = DEFAULT_ANCHOR_INSET): GalleryAnchor {
        if (rows.isEmpty()) return GalleryAnchor()
        val line = contentY + inset
        val i = upperBound { !(it.y + it.height <= line) } // first row whose bottom is below the line
        if (i == rows.size || rows[i].tiles.isEmpty()) return GalleryAnchor()
        return GalleryAnchor(rows[i].tiles.first().id, rows[i].y - line)
    }

    fun contentYForAnchor(id: String, offset: Double, inset: Double = DEFAULT_ANCHOR_INSET): Double? =
        yForId(id)?.let { it - inset - offset }

    fun centeredContentY(id: String, currentY: Double, viewHeight: Double, topInset: Double): Double? {
        val r = rowForIndex(indexOfId(id))
        if (r < 0) return null
        val row = rows[r]
        return currentY + galleryScrollDelta(row.y, row.y + row.height, currentY + topInset, currentY + viewHeight)
    }

    /** First row index for which [after] holds (rows are ordered so it is monotonic). */
    private inline fun upperBound(after: (GalleryRow) -> Boolean): Int {
        var lo = 0
        var hi = rows.size
        while (lo < hi) {
            val mid = (lo + hi) ushr 1
            if (after(rows[mid])) hi = mid else lo = mid + 1
        }
        return lo
    }

    companion object {
        /** The web client never lays out narrower than this. */
        const val MIN_CONTAINER_WIDTH = 320.0
        /** The anchor line sits this far below the visible top. */
        const val DEFAULT_ANCHOR_INSET = 8.0
    }
}
