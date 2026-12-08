package org.panbooru.core

import java.math.BigDecimal
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min

/** Production squircle radius. Mirrors `squircleRadius` in the web client's `justify.ts`. */
const val SQUIRCLE_RADIUS = 23.0

private const val SQUIRCLE_CONTROL = 0.75

/** JavaScript `String(n)` for the magnitudes used here: shortest digits, no exponent, -0 as 0. */
fun jsNumber(value: Double): String {
    if (value == 0.0) return "0"
    return BigDecimal(value.toString()).stripTrailingZeros().toPlainString()
}

/** `Math.round(v * 100) / 100`: rounds half up to two decimals. */
fun roundTwoDecimals(value: Double): Double = floor(value * 100 + 0.5) / 100

private fun n(value: Double) = jsNumber(roundTwoDecimals(value))

/** Port of `squirclePath` (src/core/squircle.cpp): an SVG path of the squircle outline. */
fun squirclePath(
    width: Double,
    height: Double,
    radius: Double = SQUIRCLE_RADIUS,
    ox: Double = 0.0,
    oy: Double = 0.0,
): String {
    val w = max(width, 0.0)
    val h = max(height, 0.0)
    val r = max(0.0, min(radius, min(w / 2, h / 2)))
    val c = r * (1 - SQUIRCLE_CONTROL)
    return listOf(
        "M ${n(ox + r)} ${n(oy)}",
        "H ${n(ox + w - r)}",
        "C ${n(ox + w - c)} ${n(oy)} ${n(ox + w)} ${n(oy + c)} ${n(ox + w)} ${n(oy + r)}",
        "V ${n(oy + h - r)}",
        "C ${n(ox + w)} ${n(oy + h - c)} ${n(ox + w - c)} ${n(oy + h)} ${n(ox + w - r)} ${n(oy + h)}",
        "H ${n(ox + r)}",
        "C ${n(ox + c)} ${n(oy + h)} ${n(ox)} ${n(oy + h - c)} ${n(ox)} ${n(oy + h - r)}",
        "V ${n(oy + r)}",
        "C ${n(ox)} ${n(oy + c)} ${n(ox + c)} ${n(oy)} ${n(ox + r)} ${n(oy)}",
        "Z",
    ).joinToString(" ")
}

/** Port of `favoriteOutline`: inset squircle for the favorite stroke. */
fun favoriteOutline(width: Double, height: Double, radius: Double = SQUIRCLE_RADIUS): String =
    squirclePath(max(0.0, width - 2), max(0.0, height - 2), max(0.0, radius - 1))

/** Port of `selectionOutline`: outer tile path plus the inset path (even-odd fill). */
fun selectionOutline(width: Double, height: Double, stroke: Double = 3.0, radius: Double = SQUIRCLE_RADIUS): String {
    val inset = max(0.0, stroke)
    return squirclePath(width, height, radius) + " " +
        squirclePath(max(0.0, width - inset * 2), max(0.0, height - inset * 2), max(0.0, radius - inset), inset, inset)
}
