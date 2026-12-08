package org.panbooru.app.theme

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Fill
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/** The favorites heart (`heart` / `heart-fill` of the Qt icon set): outlined, or [filled]. */
@Composable
fun HeartIcon(filled: Boolean, color: Color, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size)) {
        val w = this.size.width
        val h = this.size.height
        val path = Path().apply {
            moveTo(w * 0.5f, h * 0.88f)
            cubicTo(w * 0.12f, h * 0.62f, w * 0.04f, h * 0.42f, w * 0.08f, h * 0.28f)
            cubicTo(w * 0.14f, h * 0.08f, w * 0.42f, h * 0.06f, w * 0.5f, h * 0.27f)
            cubicTo(w * 0.58f, h * 0.06f, w * 0.86f, h * 0.08f, w * 0.92f, h * 0.28f)
            cubicTo(w * 0.96f, h * 0.42f, w * 0.88f, h * 0.62f, w * 0.5f, h * 0.88f)
            close()
        }
        drawPath(path, color, style = if (filled) Fill else iconStroke())
    }
}

/** The album button (`book-image`): a book with a picture on its cover. */
@Composable
fun AlbumIcon(color: Color, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size)) {
        val w = this.size.width
        val h = this.size.height
        val stroke = iconStroke()
        drawRoundRect(color, Offset(w * 0.16f, h * 0.1f), Size(w * 0.68f, h * 0.8f), CornerRadius(w * 0.08f), style = stroke)
        drawLine(color, Offset(w * 0.3f, h * 0.1f), Offset(w * 0.3f, h * 0.9f), stroke.width, StrokeCap.Round)
        val hill = Path().apply {
            moveTo(w * 0.42f, h * 0.62f)
            lineTo(w * 0.55f, h * 0.46f)
            lineTo(w * 0.72f, h * 0.62f)
        }
        drawPath(hill, color, style = stroke)
        drawCircle(color, radius = w * 0.05f, center = Offset(w * 0.64f, h * 0.3f))
    }
}

private fun DrawScope.iconStroke() = Stroke(width = 1.7.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
