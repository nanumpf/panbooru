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
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import org.panbooru.core.SQUIRCLE_RADIUS
import org.panbooru.core.squirclePath

/** The tile shape of the Qt app: [squirclePath] with its radius in dp. */
class SquircleShape(private val radius: Dp = SQUIRCLE_RADIUS.dp) : Shape {
    override fun createOutline(size: Size, layoutDirection: LayoutDirection, density: Density): Outline {
        val path = squirclePath(size.width.toDouble(), size.height.toDouble(), with(density) { radius.toPx() }.toDouble())
        return Outline.Generic(PathParser().parsePathString(path).toPath())
    }

    override fun equals(other: Any?) = other is SquircleShape && other.radius == radius
    override fun hashCode() = radius.hashCode()
}

/** Three lines, for the drawer button (no icon library). */
@Composable
fun MenuIcon(color: Color = PbColors.text, modifier: Modifier = Modifier) {
    Canvas(modifier.size(18.dp)) {
        val stroke = 1.8.dp.toPx()
        for (i in 0..2) {
            val y = size.height * (0.22f + 0.28f * i)
            drawLine(color, Offset(size.width * 0.1f, y), Offset(size.width * 0.9f, y), stroke, StrokeCap.Round)
        }
    }
}
