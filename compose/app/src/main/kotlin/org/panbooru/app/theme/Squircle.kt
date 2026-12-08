package org.panbooru.app.theme

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Outline
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import org.panbooru.core.SQUIRCLE_RADIUS
import org.panbooru.core.SQUIRCLE_CONTROL

/**
 * The tile shape of the Qt app: the same curve as [org.panbooru.core.squirclePath] (radius in dp),
 * built straight into a Path because tiles are created on every scroll.
 */
class SquircleShape(private val radius: Dp = SQUIRCLE_RADIUS.dp) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline {
        val w = size.width.coerceAtLeast(0f)
        val h = size.height.coerceAtLeast(0f)
        val r = with(density) { radius.toPx() }.coerceIn(0f, minOf(w / 2, h / 2))
        val c = r * (1 - SQUIRCLE_CONTROL.toFloat())
        val path = Path().apply {
            moveTo(r, 0f)
            lineTo(w - r, 0f)
            cubicTo(w - c, 0f, w, c, w, r)
            lineTo(w, h - r)
            cubicTo(w, h - c, w - c, h, w - r, h)
            lineTo(r, h)
            cubicTo(c, h, 0f, h - c, 0f, h - r)
            lineTo(0f, r)
            cubicTo(0f, c, c, 0f, r, 0f)
            close()
        }
        return Outline.Generic(path)
    }

    override fun equals(other: Any?) = other is SquircleShape && other.radius == radius
    override fun hashCode() = radius.hashCode()
}

/** Three lines, for the drawer button (no icon library). */
@Composable
fun MenuIcon(color: Color = PbColors.text, modifier: Modifier = Modifier) {
    Canvas(modifier.size(18.dp).semantics { contentDescription = "Open navigation" }) {
        val stroke = 1.8.dp.toPx()
        for (i in 0..2) {
            val y = size.height * (0.22f + 0.28f * i)
            drawLine(color, Offset(size.width * 0.1f, y), Offset(size.width * 0.9f, y), stroke, StrokeCap.Round)
        }
    }
}
