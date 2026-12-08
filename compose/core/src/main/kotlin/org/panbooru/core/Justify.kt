package org.panbooru.core

import kotlin.math.max

/** Gap between justified tiles. Mirrors `thumbnailGap` in the web client's `justify.ts`. */
const val THUMBNAIL_GAP = 4.0

data class JustifiedItem(val id: String, val width: Double, val height: Double)

/**
 * Port of `justifyRows` (src/core/justify.cpp, originally `panbooru/src/lib/justify.ts`).
 * Rows that reach [containerWidth] are scaled to fill it exactly; the last row keeps
 * [targetHeight] and stays short. Must match tests/vectors/justify.json exactly.
 */
fun justifyRows(
    items: List<JustifiedItem>,
    containerWidth: Double,
    targetHeight: Double,
): List<List<JustifiedItem>> {
    val rows = mutableListOf<List<JustifiedItem>>()
    val row = mutableListOf<JustifiedItem>()
    var ratio = 0.0
    fun aspect(item: JustifiedItem) = item.width / max(item.height, 1.0)

    for (item in items) {
        row += item
        ratio += aspect(item)
        val width = ratio * targetHeight + THUMBNAIL_GAP * (row.size - 1)
        if (width >= containerWidth && row.size > 1) {
            val scale = (containerWidth - THUMBNAIL_GAP * (row.size - 1)) / ratio
            rows += row.map { JustifiedItem(it.id, aspect(it) * scale, scale) }
            row.clear()
            ratio = 0.0
        }
    }
    if (row.isNotEmpty())
        rows += row.map { JustifiedItem(it.id, aspect(it) * targetHeight, targetHeight) }
    return rows
}
