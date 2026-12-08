package org.panbooru.core

import kotlin.math.abs

/** Port of `galleryScrollDelta` (src/core/galleryscroll.cpp): moves a row's center to the view's. */
fun galleryScrollDelta(rowTop: Double, rowBottom: Double, viewTop: Double, viewBottom: Double): Double {
    val delta = (rowTop + rowBottom) / 2 - (viewTop + viewBottom) / 2
    return if (abs(delta) >= 0.5) delta else 0.0
}
