package org.panbooru.core.library

/** Pure part of src/backend/library/cover.cpp (border sampling and decoding stay on the image side). */

/** Outer band, as a fraction of each image edge, averaged into the border color. */
const val BORDER_FRACTION = 0.08

/** Chosen supports at or inside this Euclidean RGB distance freeze automatic updates. */
const val STOP_DISTANCE = 30.0

data class Rgb(val r: Int, val g: Int, val b: Int)

/** A candidate whose border color has already been sampled. */
data class Scored(val id: String, val color: Rgb)

data class Support(val id: String, val distance: Double)

data class CoverMatch(val supports: List<Support>, val stopped: Boolean)

fun rgbDistance(a: Rgb, b: Rgb): Double {
    val red = (a.r - b.r).toDouble()
    val green = (a.g - b.g).toDouble()
    val blue = (a.b - b.b).toDouble()
    return Math.sqrt(red * red + green * green + blue * blue)
}

/**
 * [others] must already be distinct and exclude the primary. Stable by input order for equal
 * distances. `stopped` is true with fewer than four distinct images, or when every chosen support is
 * within [STOP_DISTANCE].
 */
fun selectSupports(primary: Rgb, others: List<Scored>): CoverMatch {
    val supports = others
        .map { Support(it.id, rgbDistance(primary, it.color)) }
        .sortedBy { it.distance } // stable
        .take(3)
    val distinct = others.size + 1
    val withinStop = supports.isNotEmpty() && supports.all { it.distance <= STOP_DISTANCE }
    return CoverMatch(supports, distinct < 4 || withinStop)
}
